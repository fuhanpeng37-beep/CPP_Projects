'use strict';
const $ = id => document.getElementById(id);
const canvas = $('chess'), ctx = canvas.getContext('2d');
const board = Array.from({ length: 15 }, () => Array(15).fill(0));
let room = null, myTurn = false, ended = false, pending = false, moves = 0, last = null;
let cursor = [7, 7], keyboard = false;
const same = (a, b) => String(a) === String(b);
const socket = new WebSocket(`${location.protocol === 'https:' ? 'wss:' : 'ws:'}//${location.host}/room`);
function draw() {
    ctx.fillStyle = '#deb77d'; ctx.fillRect(0, 0, 600, 600);
    ctx.strokeStyle = '#927044'; ctx.lineWidth = 1;
    for (let i = 0; i < 15; i++) {
        const p = 27 + i * 39;
        ctx.beginPath(); ctx.moveTo(27, p); ctx.lineTo(573, p); ctx.moveTo(p, 27); ctx.lineTo(p, 573); ctx.stroke();
    }
    ctx.fillStyle = '#755632';
    for (const [r,c] of [[3,3],[3,11],[7,7],[11,3],[11,11]]) { ctx.beginPath(); ctx.arc(27+c*39,27+r*39,4,0,Math.PI*2); ctx.fill(); }
    board.forEach((row,r) => row.forEach((color,c) => {
        if (!color) return;
        const x=27+c*39,y=27+r*39,g=ctx.createRadialGradient(x-6,y-7,1,x,y,18);
        g.addColorStop(0,color===1?'#ffffff':'#626764'); g.addColorStop(1,color===1?'#d0d4ce':'#090b0a');
        ctx.beginPath();ctx.arc(x,y,17,0,Math.PI*2);ctx.fillStyle=g;ctx.shadowColor='#0005';ctx.shadowBlur=5;ctx.shadowOffsetY=3;ctx.fill();ctx.shadowBlur=0;ctx.shadowOffsetY=0;
    }));
    if (last) { ctx.strokeStyle='#c16b3f';ctx.lineWidth=2;ctx.strokeRect(21+last[1]*39,21+last[0]*39,12,12); }
    if (keyboard) { ctx.strokeStyle='#46623c';ctx.lineWidth=2;ctx.strokeRect(9+cursor[1]*39,9+cursor[0]*39,36,36); }
}
function update() {
    const connected = socket.readyState === WebSocket.OPEN && room;
    $('chat-input').disabled = !connected; $('chat-send').disabled = !connected;
    $('moves').textContent = `已落子 ${moves} 手`;
    $('turn').textContent = ended ? '对局已结束' : !connected ? '等待双方就绪' : pending ? '落子确认中…' : myTurn ? '轮到你落子' : '等待对手落子';
    canvas.setAttribute('aria-disabled', String(!connected || ended || !myTurn || pending));
}
function put(row,col) {
    if (!room || ended || !myTurn || pending || socket.readyState !== WebSocket.OPEN) return;
    if (row<0 || row>14 || col<0 || col>14 || board[row][col]) return;
    socket.send(JSON.stringify({optype:'put_chess',room_id:room.room_id,uid:room.uid,row,col})); pending=true;update();
}
canvas.onclick = event => {
    const rect=canvas.getBoundingClientRect(); keyboard=false;
    put(Math.round(((event.clientY-rect.top)*600/rect.height-27)/39),Math.round(((event.clientX-rect.left)*600/rect.width-27)/39)); draw();
};
canvas.onkeydown = event => {
    const direction={ArrowUp:[-1,0],ArrowDown:[1,0],ArrowLeft:[0,-1],ArrowRight:[0,1]}[event.key];
    if (direction) { event.preventDefault();keyboard=true;cursor=cursor.map((n,i)=>Math.max(0,Math.min(14,n+direction[i])));draw(); }
    else if (event.key==='Enter' || event.key===' ') { event.preventDefault();put(...cursor); }
};
socket.onopen = () => { $('screen').textContent='连接已建立，等待双方进入房间…';update(); };
socket.onclose = () => { $('screen').textContent='连接已断开，请返回大厅。'; pending=false;update(); };
socket.onerror = () => { $('screen').textContent='连接失败，请检查网络或返回大厅。'; };
socket.onmessage = event => {
    let data;try { data=JSON.parse(event.data); } catch { $('screen').textContent='收到无法识别的消息';return; }
    if (data.result===false || data.result==='false') {
        if(data.optype==='chat') $('chat-error').textContent=data.reason || '发送失败';
        else { pending=false;$('screen').textContent=data.reason || '操作失败';update(); } return;
    }
    if (data.optype==='room_ready') {
        if (room) return;
        room=data;myTurn=same(room.uid,room.white_id);
        $('room-id').textContent=`房间 #${room.room_id}`;
        for (const color of ['white','black']) { $(color+'-id').textContent=`玩家 ${room[color+'_id']}`;$(color+'-label').textContent=same(room.uid,room[color+'_id'])?'· 你':'· 对手'; }
        $('screen').textContent='对局开始，祝你落子从容。';update();
    } else if (data.optype==='put_chess' && room && !ended) {
        const {row,col}=data;
        if(Number.isInteger(row)&&Number.isInteger(col)&&row>=0&&row<15&&col>=0&&col<15&&!board[row][col]) { board[row][col]=same(data.uid,room.white_id)?1:2;moves++;last=[row,col]; }
        if(same(data.uid,room.uid)) pending=false;
        myTurn=!same(data.uid,room.uid);
        if(data.winner != null && String(data.winner)!=='0') { ended=true;myTurn=false;pending=false;$('result').hidden=false;$('result').textContent=same(data.winner,room.uid)?'恭喜你，赢下了这一局！':'本局惜败，下次再战。';$('screen').textContent=data.reason || '对局已结束'; }
        draw();update();
    } else if (data.optype==='chat' && room) {
        $('chat-empty')?.remove();const item=document.createElement('div');item.className='message'+(same(data.uid,room.uid)?' self':'');
        const label=document.createElement('small');label.textContent=same(data.uid,room.uid)?'你':'对手';const text=document.createElement('p');text.textContent=data.message;item.append(label,text);$('messages').append(item);$('messages').scrollTop=$('messages').scrollHeight;
    }
};
$('chat-form').onsubmit = event => {
    event.preventDefault();const message=$('chat-input').value.trim();
    if(!message || !room || socket.readyState!==WebSocket.OPEN) return;
    socket.send(JSON.stringify({optype:'chat',room_id:room.room_id,uid:room.uid,message}));$('chat-input').value='';$('chat-error').textContent='';
};
for(const id of ['leave','home-link']) $(id).onclick = event => { if(room&&!ended&&!confirm('对局尚未结束，离开将被判负。确定离开吗？')) event.preventDefault(); };
window.addEventListener('pagehide',()=>socket.close());
draw();update();
