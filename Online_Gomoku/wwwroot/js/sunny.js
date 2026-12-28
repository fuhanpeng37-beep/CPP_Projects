'use strict';
let toastTimer;
function notify(message, error = false) {
    const box = document.getElementById('toast');
    clearTimeout(toastTimer);
    box.textContent = message;
    box.classList.toggle('error', error);
    box.hidden = false;
    toastTimer = setTimeout(
        () => {
            box.hidden = true;
        },
        error ? 4600 : 2200,
    );
}
// 跨页面跳转后再显示通知，避免跳转时提示消失。
function nextNotice(path, message, error = false) {
    try {
        sessionStorage.setItem('sunny-notice', JSON.stringify({ path, message, error }));
    } catch {
        notify(message, error);
    }
}
try {
    const notice = JSON.parse(sessionStorage.getItem('sunny-notice'));
    sessionStorage.removeItem('sunny-notice');
    if (notice?.path === location.pathname) notify(notice.message, notice.error);
} catch {
    /* 浏览器可能禁用会话存储 */
}
