'use strict';
const $ = id => document.getElementById(id);
let socket, matching = false, ready = false, pending = false;
function status(text, error = false) { $('status').textContent = text; $('status').classList.toggle('error', error); }
function render() {
    $('match-button').disabled = !ready || pending;
    $('match-button').textContent = pending ? '正在处理…' : !ready ? '等待大厅就绪…' : matching ? '取消匹配' : '开始匹配';
    $('match-title').textContent = matching ? '正在寻找对手…' : '准备好下一局了吗？';
    $('match-panel').classList.toggle('waiting', matching);
}
async function connect() {
    ready = false; matching = false; pending = false; render(); $('retry').hidden = true;
    status('正在获取用户信息…');
    try {
        const response = await fetch('/Info', { credentials: 'same-origin', cache: 'no-store', headers: { Accept: 'application/json' } });
        const user = await response.json();
        if (!response.ok || user.result === false) {
            status(user.reason || '获取用户信息失败', true);
            if ([400, 401, 403].includes(response.status)) { alert(user.reason || '请重新登录'); location.replace('/login.html'); }
            else $('retry').hidden = false;
            return;
        }
        if (typeof user.username !== 'string') throw new Error('用户信息格式错误');
        $('username').textContent = user.username; $('avatar').textContent = user.username.slice(0, 1);
        $('user-id').textContent = `用户 ID · ${user.id}`;
        $('score').textContent = user.score; $('total').textContent = user.total_count; $('wins').textContent = user.win_count;
        $('rate').textContent = user.total_count > 0 ? (user.win_count / user.total_count * 100).toFixed(1) + '%' : '0.0%';
        status('正在连接大厅…');
        socket = new WebSocket(`${location.protocol === 'https:' ? 'wss:' : 'ws:'}//${location.host}/hall`);
        socket.onopen = () => status('已连接，等待大厅就绪…');
        socket.onclose = () => { ready = false; pending = false; matching = false; render(); status('连接已断开，请重新连接。', true); $('retry').hidden = false; };
        socket.onerror = () => status('连接失败，请检查网络。', true);
        socket.onmessage = event => {
            let data; try { data = JSON.parse(event.data); } catch { status('收到无法识别的消息', true); return; }
            if (data.result === false || data.result === 'false') { pending = false; render(); status(data.reason || '操作失败', true); return; }
            switch (data.optype) {
                case 'hall_ready': ready = true; status('大厅已就绪，随时开始一局。'); break;
                case 'match_start': matching = true; pending = false; status('匹配中，你可以随时取消。'); break;
                case 'match_stop': matching = false; pending = false; status('已取消匹配。'); break;
                case 'match_success': ready = false; status('匹配成功，正在进入房间…'); location.replace('/game_room.html'); break;
            }
            render();
        };
    } catch { status('加载失败，请检查网络后重试。', true); $('retry').hidden = false; }
}
$('match-button').onclick = () => {
    if (!ready || pending || socket?.readyState !== WebSocket.OPEN) return;
    socket.send(JSON.stringify({ optype: matching ? 'match_stop' : 'match_start' })); pending = true; render();
};
$('retry').onclick = connect;
window.addEventListener('pagehide', () => socket?.close());
connect();
