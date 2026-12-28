'use strict';

const $ = (id) => document.getElementById(id);
const labels = {
    connecting: '等待大厅就绪…',
    idle: '开始匹配',
    starting: '正在加入队列…',
    matching: '取消匹配',
    stopping: '正在取消…',
    matched: '正在进入房间…',
    offline: '未连接',
};
let socket = null;
let state = 'connecting';

function showStatus(text, error = false) {
    $('status').textContent = text;
    $('status').classList.toggle('error', error);
}

function setState(next) {
    state = next;
    const queued = state === 'matching' || state === 'stopping';
    $('match-button').disabled = state !== 'idle' && state !== 'matching';
    $('match-button').hidden = state === 'offline';
    $('retry').hidden = state !== 'offline';
    $('match-button').textContent = labels[state];
    $('match-title').textContent = queued ? '匹配中' : '游戏大厅';
    $('match-panel').classList.toggle('waiting', queued);
}

function disconnect() {
    const current = socket;
    socket = null;
    if (!current) return;
    // 大厅断开时服务端只移除在线记录，离开前主动退出匹配队列。
    if (current.readyState === WebSocket.OPEN && ['starting', 'matching'].includes(state)) {
        current.send(JSON.stringify({ optype: 'match_stop' }));
    }
    current.close();
}

function handleMessage(data) {
    const { optype, result, reason } = data;
    if (result === false) {
        if (optype === 'hall_ready') {
            setState('offline');
            disconnect();
            showStatus(reason || '无法进入大厅，请重试。', true);
            // 服务端使用同一种应答表示重复登录和会话失效。
            if (reason?.includes('重新登录')) {
                nextNotice('/login.html', reason, true);
                location.replace('/login.html');
            }
            return;
        }
        if (state === 'starting') setState('idle');
        if (state === 'stopping') setState('matching');
        showStatus(reason || '操作失败，请重试。', true);
        return;
    }
    if (result !== true) return;
    switch (optype) {
        case 'hall_ready':
            if (state !== 'connecting') return;
            setState('idle');
            showStatus(reason || '大厅已就绪。');
            break;
        case 'match_start':
            if (state !== 'starting') return;
            setState('matching');
            showStatus(reason || '匹配中，你可以随时取消。');
            notify('进入匹配队列成功');
            break;
        case 'match_stop':
            if (state !== 'stopping') return;
            setState('idle');
            showStatus(reason || '已取消匹配。');
            notify('停止匹配');
            break;
        case 'match_success':
            // 房间创建时已开始计时，跨页面保留匹配成功时间。
            try {
                sessionStorage.setItem('sunny-matched-at', String(Date.now()));
            } catch {
                // 禁用存储时由房间页估算剩余时间。
            }
            setState('matched');
            showStatus('匹配成功，正在进入房间…');
            // 服务端会拒绝仍在大厅的玩家，等关闭握手完成再进房间。
            socket.close();
            break;
    }
}

async function connect() {
    setState('connecting');
    showStatus('正在获取用户信息…');
    try {
        const response = await fetch('/Info', {
            credentials: 'same-origin',
            cache: 'no-store',
            headers: { Accept: 'application/json' },
        });
        const user = await response.json();
        if (!response.ok || user.result === false) {
            showStatus(user.reason || '获取用户信息失败', true);
            if ([400, 401, 403].includes(response.status)) {
                nextNotice('/login.html', user.reason || '请重新登录', true);
                location.replace('/login.html');
            } else setState('offline');
            return;
        }
        if (typeof user.username !== 'string') throw new Error('用户信息格式错误');
        $('username').textContent = user.username;
        $('score').textContent = user.score;
        $('total').textContent = user.total_count;
        $('rate').textContent =
            user.total_count > 0 ? ((user.win_count / user.total_count) * 100).toFixed(1) + '%' : '0.0%';
        showStatus('正在连接大厅…');
        const protocol = location.protocol === 'https:' ? 'wss:' : 'ws:';
        const current = new WebSocket(`${protocol}//${location.host}/hall`);
        socket = current;
        current.onopen = () => {
            if (socket === current) showStatus('已连接，等待大厅就绪…');
        };
        current.onclose = () => {
            if (socket !== current) return;
            socket = null;
            if (state === 'matched') {
                location.replace('/game_room.html');
                return;
            }
            setState('offline');
            showStatus('连接已断开，请重新连接。', true);
        };
        current.onmessage = (event) => {
            if (socket !== current || state === 'matched') return;
            let data;
            try {
                data = JSON.parse(event.data);
            } catch {
                showStatus('收到无法识别的消息', true);
                return;
            }
            if (data && typeof data === 'object') handleMessage(data);
        };
    } catch {
        setState('offline');
        showStatus('加载失败，请检查网络后重试。', true);
    }
}

$('match-button').onclick = () => {
    if (socket?.readyState !== WebSocket.OPEN) return;
    if (state !== 'idle' && state !== 'matching') return;
    const start = state === 'idle';
    socket.send(JSON.stringify({ optype: start ? 'match_start' : 'match_stop' }));
    setState(start ? 'starting' : 'stopping');
};
$('retry').onclick = connect;
window.addEventListener('pagehide', disconnect);
window.addEventListener('pageshow', (event) => {
    if (event.persisted) connect();
});
connect();
