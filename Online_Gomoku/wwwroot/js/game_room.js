'use strict';
const $ = (id) => document.getElementById(id);
const canvas = $('chess'),
    ctx = canvas.getContext('2d');
const board = Array.from({ length: 15 }, () => Array(15).fill(0));
const readyDialog = $('ready-dialog');
const resultDialog = $('result-dialog');
let room = null,
    started = false,
    readyPending = false,
    myTurn = false,
    ended = false,
    pending = false,
    moves = 0,
    last = null;
let cursor = [7, 7],
    keyboard = false;
const same = (a, b) => String(a) === String(b);
const socket = new WebSocket(
    `${location.protocol === 'https:' ? 'wss:' : 'ws:'}//${location.host}/room`,
);
function draw() {
    ctx.clearRect(0, 0, 600, 600);
    ctx.strokeStyle = '#61311d';
    ctx.lineWidth = 1.45;
    for (let i = 0; i < 15; i++) {
        const p = 27 + i * 39;
        ctx.beginPath();
        ctx.moveTo(27, p);
        ctx.lineTo(573, p);
        ctx.moveTo(p, 27);
        ctx.lineTo(p, 573);
        ctx.stroke();
    }
    ctx.font = 'bold 15px sans-serif';
    ctx.textAlign = 'center';
    ctx.textBaseline = 'middle';
    ctx.fillStyle = '#552d18';
    for (let i = 0; i < 15; i++) {
        ctx.fillText(String(i + 1), 27 + i * 39, 589);
        ctx.fillText(String(15 - i), 12, 27 + i * 39);
    }
    ctx.fillStyle = '#755632';
    for (const [r, c] of [
        [3, 3],
        [3, 11],
        [7, 7],
        [11, 3],
        [11, 11],
    ]) {
        ctx.beginPath();
        ctx.arc(27 + c * 39, 27 + r * 39, 4, 0, Math.PI * 2);
        ctx.fill();
    }
    board.forEach((row, r) =>
        row.forEach((color, c) => {
            if (!color) return;
            const x = 27 + c * 39,
                y = 27 + r * 39,
                g = ctx.createRadialGradient(x - 6, y - 7, 1, x, y, 18);
            g.addColorStop(0, color === 1 ? '#ffffff' : '#626764');
            g.addColorStop(1, color === 1 ? '#d0d4ce' : '#090b0a');
            ctx.beginPath();
            ctx.arc(x, y, 17, 0, Math.PI * 2);
            ctx.fillStyle = g;
            ctx.shadowColor = '#0005';
            ctx.shadowBlur = 5;
            ctx.shadowOffsetY = 3;
            ctx.fill();
            ctx.shadowBlur = 0;
            ctx.shadowOffsetY = 0;
        }),
    );
    if (last) {
        ctx.strokeStyle = '#c16b3f';
        ctx.lineWidth = 2;
        ctx.strokeRect(21 + last[1] * 39, 21 + last[0] * 39, 12, 12);
    }
    if (keyboard) {
        ctx.strokeStyle = '#46623c';
        ctx.lineWidth = 2;
        ctx.beginPath();
        ctx.arc(27 + cursor[1] * 39, 27 + cursor[0] * 39, 13, 0, Math.PI * 2);
        ctx.stroke();
    }
}
let moveTimer, chatTimer, destination;
function clearMove() {
    clearTimeout(moveTimer);
    pending = false;
}

function update() {
    const connected = socket.readyState === WebSocket.OPEN && room;
    for (const button of $('quick-chat').children) button.disabled = !connected;
    $('chat-input').disabled = !connected;
    $('chat-send').disabled = !connected;
    $('turn').hidden = ended;
    $('moves').textContent = `已落子 ${moves} 手`;
    $('turn').textContent = ended
        ? '对局已结束'
        : !connected || !started
          ? '等待双方就绪'
          : pending
            ? '落子确认中…'
            : myTurn
              ? '轮到你落子'
              : '等待对手落子';
    canvas.setAttribute('aria-disabled', String(!connected || ended || !myTurn || pending));
}
function put(row, col) {
    if (!started || ended || !myTurn || pending || socket.readyState !== WebSocket.OPEN) return;
    if (row < 0 || row > 14 || col < 0 || col > 14 || board[row][col]) return;
    socket.send(JSON.stringify({ optype: 'put_chess', room_id: room.room_id, round: roundNumber, row, col }));
    pending = true;
    update();
    // 未确认时保持锁定，避免重复落子。
    moveTimer = setTimeout(() => {
        $('screen').textContent = '还未收到落子确认，请等待服务器响应。';
    }, 8000);
}
canvas.onclick = (event) => {
    const rect = canvas.getBoundingClientRect();
    keyboard = false;
    put(
        Math.round((((event.clientY - rect.top) * 600) / rect.height - 27) / 39),
        Math.round((((event.clientX - rect.left) * 600) / rect.width - 27) / 39),
    );
    draw();
};
canvas.onkeydown = (event) => {
    const direction = { ArrowUp: [-1, 0], ArrowDown: [1, 0], ArrowLeft: [0, -1], ArrowRight: [0, 1] }[
        event.key
    ];
    if (direction) {
        event.preventDefault();
        keyboard = true;
        cursor = cursor.map((n, i) => Math.max(0, Math.min(14, n + direction[i])));
        draw();
    } else if (event.key === 'Enter' || event.key === ' ') {
        event.preventDefault();
        put(...cursor);
    }
};
function leaveRoom(url) {
    if (destination) return;
    destination = url;
    clearTimeout(readyTimer);
    if (socket.readyState === WebSocket.CLOSED) location.replace(url);
    else socket.close();
}

socket.onopen = () => {
    $('screen').textContent = '正在确认房间信息…';
    update();
};
socket.onclose = () => {
    if (ended) stopInvitation('连接已断开，请返回大厅。', true);
    clearTimeout(readyTimer);
    clearMove();
    clearTimeout(chatTimer);
    update();
    if (destination) location.replace(destination);
    else if (!ended) {
        readyDialog.close();
        $('screen').textContent = '连接已断开，请返回大厅。';
    }
};

function handleFailure({ optype, reason }) {
    if (optype === 'rematch_error') {
        if (ended) {
            setRematchBusy(false);
            $('rematch-status').textContent = reason;
        }
        return;
    }
    // 服务端在房间中也用 hall_ready 通知会话失效。
    if (
        optype === 'hall_ready' ||
        optype === 'room_ready' ||
        (optype === 'unknow' && reason?.includes('找不到你的房间'))
    ) {
        const message = reason || '无法进入房间，请重新匹配。';
        $('screen').textContent = message;

        const login = optype === 'hall_ready' || message.includes('已登录');
        const url = login ? '/login.html' : '/game_hall.html';
        nextNotice(url, message, true);
        leaveRoom(url);
    } else if (readyDialog.open) {
        readyPending = false;
        renderReady();
        $('ready-hint').textContent = reason || '准备失败，请重试。';
    } else if (optype === 'chat') {
        clearTimeout(chatTimer);
        $('chat-error').textContent = reason || '发送失败';
    } else if (!ended) {
        clearMove();
        $('screen').textContent = reason || '操作失败';
        update();
    }
}

function enterRoom(data) {
    if (room) return;
    const { room_id, uid, white_id, black_id } = data;
    if (
        [room_id, uid, white_id, black_id].some((id) => id == null) ||
        same(white_id, black_id) ||
        (!same(uid, white_id) && !same(uid, black_id))
    ) {
        $('screen').textContent = '房间信息不完整，请返回大厅。';
        return;
    }
    room = data;

    $('room-id').textContent = `房间 #${room_id}`;
    renderPlayers();
    $('screen').textContent = '双方准备后开始对局';
    renderReady();
    readyDialog.showModal();
    startReadyClock();
    update();
}

let readyTimer;
function startReadyClock() {
    const duration = 30000;
    let matchedAt = performance.timeOrigin;
    try {
        const saved = Number(sessionStorage.getItem('sunny-matched-at'));
        sessionStorage.removeItem('sunny-matched-at');
        if (saved > 0 && saved <= Date.now()) matchedAt = saved;
    } catch {
        // 无法读取大厅时间时，从房间页面开始加载时计时。
    }
    const deadline = matchedAt + duration;
    function tick() {
        const left = Math.max(0, deadline - Date.now());
        $('ready-seconds').textContent = Math.ceil(left / 1000);
        $('ready-fill').style.transform = `scaleX(${Math.min(1, left / duration)})`;
        $('ready-clock').classList.toggle('urgent', left <= 5000);
        if (left > 0) {
            readyTimer = setTimeout(tick, Math.min(250, left));
        } else {
            // 由服务端决定最终开局或取消，避免与最后一刻的准备消息冲突。
            $('ready').disabled = true;
            $('ready-hint').textContent = '准备时间已到，等待服务器确认…';
        }
    }
    tick();
}

function renderReady() {
    const white = same(room.uid, room.white_id);
    const mine = white ? room.white_ready : room.black_ready;
    for (const color of ['white', 'black']) {
        const badge = $(color + '-ready');
        const ready = room[color + '_ready'] === true;
        badge.textContent = ready ? '已准备' : '未准备';
        badge.classList.toggle('ready', ready);
    }
    if ($('ready-seconds').textContent === '0') return;
    $('ready').disabled = mine || readyPending;
    $('ready').textContent = mine ? '已准备' : readyPending ? '确认中…' : '准备';
    $('ready-hint').textContent = mine
        ? `你执${white ? '白' : '黑'}棋，正在等待对手准备…`
        : `你执${white ? '白' : '黑'}棋，双方准备后白棋先行`;
}

$('ready').onclick = () => {
    if ($('ready').disabled || socket.readyState !== WebSocket.OPEN || destination) return;
    socket.send(JSON.stringify({ optype: 'player_ready', room_id: room.room_id }));
    readyPending = true;
    renderReady();
};
readyDialog.oncancel = (event) => event.preventDefault();
$('cancel-ready').onclick = () => leaveRoom('/game_hall.html');
function renderPlayers() {
    for (const color of ['white', 'black']) {
        const player = room[color + '_id'];
        $(color + '-id').textContent = `玩家 ${player}`;
        $(color + '-label').textContent = same(room.uid, player) ? '你' : '对手';
    }
}

let roundNumber = 1;
let invitation = null;
let inviteTimer;

function showResult() {
    chatSheet.close();
    if (!resultDialog.open) resultDialog.showModal();
}

function setRematchBusy(busy) {
    $('rematch').disabled = $('rematch-reject').disabled = busy;
}

function stopInvitation(message, unavailable = false) {
    clearInterval(inviteTimer);
    invitation = null;
    setRematchBusy(false);
    $('rematch-actions').hidden = unavailable;
    $('rematch-actions').classList.remove('inviting');
    $('rematch-reject').hidden = true;
    $('rematch').textContent = '再来一局';
    $('rematch-status').textContent = message;
    $('show-result').textContent = unavailable ? '查看结算' : '结算与再战';
}

function sendRematch(optype) {
    if (!ended || destination || socket.readyState !== WebSocket.OPEN || $('rematch').disabled) return;
    setRematchBusy(true);
    socket.send(JSON.stringify({
        optype, room_id: room.room_id, round: roundNumber, invite_id: invitation?.invite_id,
    }));
}

$('show-result').onclick = showResult;
$('result-hall').onclick = () => leaveRoom('/game_hall.html');
$('rematch-reject').onclick = () => sendRematch('rematch_reject');
$('rematch').onclick = () => {
    if (!invitation) return sendRematch('rematch_request');
    sendRematch(same(invitation.inviter, room.uid) ? 'rematch_cancel' : 'rematch_accept');
};

function handleRematch(data) {
    if (!ended) return;
    if (data.optype === 'rematch_start') {
        if (data.round !== roundNumber + 1) return;
        roundNumber = data.round;
        stopInvitation('');
        resultDialog.close();
        chatSheet.close();
        room.white_id = data.white_id;
        room.black_id = data.black_id;
        renderPlayers();
        for (const row of board) row.fill(0);
        clearMove();
        moves = 0;
        last = null;
        cursor = [7, 7];
        keyboard = false;
        ended = false;
        myTurn = same(room.uid, room.white_id);
        $('result').hidden = $('show-result').hidden = true;
        $('screen').textContent = '';
        draw();
        update();
        notify(`第 ${roundNumber} 局开始，你执${myTurn ? '白棋，先行' : '黑棋，后手'}`);
        return;
    }
    if (data.round !== roundNumber) return;
    if (data.optype === 'rematch_request') {
        invitation = data;
        const mine = same(data.inviter, room.uid);
        const deadline = Date.now() + data.seconds * 1000;
        setRematchBusy(false);
        $('rematch-actions').classList.toggle('inviting', mine);
        $('rematch-reject').hidden = mine;
        $('rematch').textContent = mine ? '撤回邀请' : '接受再战';
        $('show-result').textContent = mine ? '等待回应' : '查看邀请';
        function tick() {
            const seconds = Math.max(0, Math.ceil((deadline - Date.now()) / 1000));
            $('rematch-status').textContent =
                (mine ? '等待对手回应' : '对手邀请你再战') + ` · ${seconds} 秒`;
            if (!seconds) {
                clearInterval(inviteTimer);
                setRematchBusy(true);
            }
        }
        clearInterval(inviteTimer);
        inviteTimer = setInterval(tick, 250);
        tick();
        showResult();
    } else if (data.optype === 'rematch_cancel' || data.optype === 'rematch_reject') {
        stopInvitation(data.reason, data.left);
        if (!resultDialog.open) $('screen').textContent = data.reason;
    }
}

function handlePreparation(data) {
    if (started || ended) return;
    if (data.optype === 'game_cancel') {
        ended = true;
        nextNotice('/game_hall.html', data.reason || '对局已取消');
        return leaveRoom('/game_hall.html');
    }
    room.white_ready = data.white_ready;
    room.black_ready = data.black_ready;
    if (data.optype === 'ready_update') return renderReady();
    started = true;
    clearTimeout(readyTimer);
    readyDialog.close();
    myTurn = same(room.uid, room.white_id);
    $('screen').textContent = '';
    update();
}

function receiveMove({ row, col, uid, winner, reason }) {
    if (ended) return;
    const finished = same(winner, room.white_id) || same(winner, room.black_id);
    // 掉线判胜时坐标可能是 -1，也可能是尚未生效的落子请求。
    const disconnected = finished && (row === -1 || col === -1 || reason?.includes('掉线'));
    if (!disconnected) {
        if (
            !Number.isInteger(row) ||
            !Number.isInteger(col) ||
            row < 0 ||
            row >= 15 ||
            col < 0 ||
            col >= 15 ||
            board[row][col]
        )
            return;
        board[row][col] = same(uid, room.white_id) ? 1 : 2;
        moves++;
        last = [row, col];
        myTurn = !same(uid, room.uid);
        if (!myTurn) clearMove();
        $('screen').textContent = '';
        draw();
    }
    if (finished) {
        clearMove();
        ended = true;
        if (leaveDialog.open) leaveDialog.close('stay');
        myTurn = false;
        $('screen').textContent = disconnected ? '对局因掉线结束。' : '对局已结束。';
        $('result').hidden = false;
        $('result').textContent = same(winner, room.uid)
            ? '恭喜你，赢下了这一局！'
            : '本局惜败，下次再战。';
        const won = same(winner, room.uid);
        resultDialog.classList.toggle('win', won);
        $('winner-color').textContent = same(winner, room.white_id) ? '白棋获胜' : '黑棋获胜';
        $('result-title').textContent = won ? '你赢了！' : '本局惜败';
        $('result-detail').textContent =
            (disconnected ? '对手已离开' : '五子连珠') + ` · 共 ${moves} 手`;
        $('show-result').hidden = false;
        stopInvitation(disconnected ? '' : '再战将交换黑白棋，白棋先行', disconnected);
        showResult();
    }
    update();
}

const mobile = matchMedia('(max-width: 850px)');
const chatSheet = $('chat-sheet');
const panel = $('chat-panel');
const messages = $('messages');
const bubble = document.createElement('button');
bubble.id = 'chat-bubble';
bubble.className = 'mobile-chat';
bubble.hidden = true;
bubble.append(document.createElement('span'));
let unread = 0, bubbleTimer;

function markRead() {
    unread = 0;
    $('unread').hidden = true;
    bubble.hidden = true;
    clearTimeout(bubbleTimer);
}

function fitKeyboard() {
    if (!chatSheet.open || !window.visualViewport) return;
    const view = window.visualViewport;
    chatSheet.style.setProperty('--visible-height', Math.max(0, view.height - 24) + 'px');
    chatSheet.style.bottom = Math.max(0, innerHeight - view.height - view.offsetTop) + 'px';
}

function openChat() {
    if (!mobile.matches || chatSheet.open) return;
    markRead();
    chatSheet.showModal();
    fitKeyboard();
    messages.scrollTop = messages.scrollHeight;
}

function layoutChat() {
    // 复用同一个聊天面板，切换屏幕宽度时保留记录与草稿。
    if (mobile.matches) chatSheet.append(panel);
    else {
        chatSheet.close();
        chatSheet.after(panel);
        markRead();
        messages.scrollTop = messages.scrollHeight;
    }
}

mobile.addEventListener('change', layoutChat);
window.visualViewport?.addEventListener('resize', fitKeyboard);
window.visualViewport?.addEventListener('scroll', fitKeyboard);
layoutChat();
$('chat-open').onclick = $('chat-preview').onclick = bubble.onclick = openChat;
$('chat-close').onclick = () => chatSheet.close();
chatSheet.onclick = (event) => {
    if (event.target === chatSheet && event.clientY < chatSheet.getBoundingClientRect().top)
        chatSheet.close();
};

function previewChat(message, self) {
    $('latest').textContent = (self ? '你：' : '对手：') + message;
    if (self || !mobile.matches || chatSheet.open) return;
    unread++;
    $('unread').textContent = unread > 99 ? '99+' : unread;
    $('unread').hidden = false;
    const opponent = same(room.uid, room.white_id) ? 'black' : 'white';
    $(opponent + '-label').closest('.player').append(bubble);
    bubble.firstChild.textContent = message;
    bubble.hidden = false;
    clearTimeout(bubbleTimer);
    bubbleTimer = setTimeout(() => { bubble.hidden = true; }, 4000);
}

function receiveChat(data) {
    if (typeof data.message !== 'string') return;
    const self = same(data.uid, room.uid);
    if (self) {
        clearTimeout(chatTimer);
        $('chat-error').textContent = '';
    }
    $('chat-empty')?.remove();
    const item = document.createElement('div');
    item.className = self ? 'message self' : 'message';
    const label = document.createElement('small');
    label.textContent = self ? '你' : '对手';
    const text = document.createElement('p');
    text.textContent = data.message;
    item.append(label, text);
    messages.append(item);
    messages.scrollTop = messages.scrollHeight;
    previewChat(data.message, self);
}

socket.onmessage = (event) => {
    if (destination) return;
    let data;
    try {
        data = JSON.parse(event.data);
    } catch {
        $('screen').textContent = '收到无法识别的消息';
        return;
    }
    if (!data || typeof data !== 'object') return;
    if (data.result === false) return handleFailure(data);
    if (data.result !== true) return;
    if (data.optype === 'room_ready') return enterRoom(data);
    if (!room || !same(data.room_id, room.room_id)) return;
    if (data.optype?.startsWith('rematch_')) return handleRematch(data);
    // 准备与取消事件只有房间号，没有玩家 uid。
    if (['ready_update', 'game_start', 'game_cancel'].includes(data.optype))
        return handlePreparation(data);
    if (!started || (!same(data.uid, room.white_id) && !same(data.uid, room.black_id))) return;
    if (data.optype === 'put_chess') receiveMove(data);
    if (data.optype === 'chat') receiveChat(data);
};

function sendChat(message) {
    if (!message || !room || socket.readyState !== WebSocket.OPEN) return;
    socket.send(JSON.stringify({ optype: 'chat', room_id: room.room_id, uid: room.uid, message }));
    $('chat-error').textContent = '';
    clearTimeout(chatTimer);
    chatTimer = setTimeout(() => {
        $('chat-error').textContent = '尚未收到服务器的消息确认。';
    }, 8000);
    return true;
}

$('chat-form').onsubmit = (event) => {
    event.preventDefault();
    if (sendChat($('chat-input').value.trim())) $('chat-input').value = '';
};
$('quick-chat').onclick = (event) => {
    if (event.target.matches('button')) sendChat(event.target.textContent);
};

const leaveDialog = $('leave-dialog');
for (const id of ['leave', 'home-link']) {
    $(id).onclick = (event) => {
        event.preventDefault();
        const url = $(id).href;
        if (!started || ended || socket.readyState !== WebSocket.OPEN) return leaveRoom(url);
        leaveDialog.returnValue = 'stay';
        leaveDialog.onclose = () => {
            if (leaveDialog.returnValue === 'leave') leaveRoom(url);
        };
        leaveDialog.showModal();
    };
}
window.addEventListener('pagehide', () => socket.close());
draw();
update();
