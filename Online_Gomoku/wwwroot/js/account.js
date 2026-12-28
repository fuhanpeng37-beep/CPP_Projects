'use strict';
const $ = (id) => document.getElementById(id);
const page = document.body.dataset.page;
async function loadUser() {
    try {
        const response = await fetch('/Info', { cache: 'no-store', credentials: 'same-origin' });
        const data = await response.json();
        if (!response.ok || data.result === false) {
            if (![400, 401, 403].includes(response.status)) throw new Error();
            if (page === 'info') {
                nextNotice('/login.html', data.reason || '请重新登录', true);
                location.replace('/login.html');
            } else $('hallLink').href = '/login.html';
            return;
        }
        if (typeof data.username !== 'string') throw new Error();
        if (page === 'index') {
            $('login-link').hidden = $('account-link').hidden = true;
            $('profile').hidden = false;
            $('profile').querySelector('a').lastChild.textContent = data.username;
            return;
        }
        for (const key of ['id', 'username', 'score', 'total_count', 'win_count'])
            $(key).textContent = data[key] ?? '—';
        $('rate').textContent =
            (data.total_count ? (100 * data.win_count) / data.total_count : 0).toFixed(1) + '%';
        $('details').hidden = false;
        $('logout').hidden = false;
        $('status').hidden = true;
    } catch {
        if (page === 'info') $('status').textContent = '加载失败，请刷新重试。';
        else notify('暂时无法获取登录状态', true);
    }
}

async function submit(event) {
    event.preventDefault();
    const button = this.querySelector('button');
    if (button.disabled) return;
    const username = $('username').value.trim(),
        password = $('password').value;
    const error = $('error');
    const registering = page === 'register';
    if (!username || !password) {
        error.textContent = '请输入用户名和密码';
        return;
    }
    if (registering && password !== $('confirm').value) {
        error.textContent = '两次输入的密码不一致';
        return;
    }
    error.textContent = '';
    button.disabled = true;
    try {
        const response = await fetch(registering ? '/Register' : '/Login', {
            method: 'POST',
            headers: { 'Content-Type': 'application/json' },
            body: JSON.stringify({ username, password }),
        });
        const data = await response.json();
        if (!response.ok || data.result !== true) {
            error.textContent = data.reason || '操作失败，请重试。';
            return;
        }
        if (registering) nextNotice('/login.html', data.reason || '注册成功，请登录');
        location.replace(registering ? '/login.html' : '/game_hall.html');
    } catch {
        error.textContent = '连接失败，请检查网络后重试。';
    } finally {
        button.disabled = false;
    }
}
if (page === 'index' || page === 'info') loadUser();
else $(page + 'Form').addEventListener('submit', submit);

if (page === 'info') {
    $('logout').onclick = async function () {
        this.disabled = true;
        this.textContent = '退出中…';
        try {
            const response = await fetch('/Logout', { method: 'POST', credentials: 'same-origin' });
            const data = await response.json().catch(() => null);
            if (!response.ok || data?.result !== true) {
                notify(data?.reason || '服务器未确认退出，请稍后重试。', true);
                return;
            }
            nextNotice('/login.html', '已退出登录');
            location.replace('/login.html');
        } catch {
            notify('连接失败，请重试。', true);
        } finally {
            this.disabled = false;
            this.textContent = '退出登录';
        }
    };
}
window.addEventListener('pageshow', (event) => {
    if (event.persisted && (page === 'index' || page === 'info')) location.reload();
});
