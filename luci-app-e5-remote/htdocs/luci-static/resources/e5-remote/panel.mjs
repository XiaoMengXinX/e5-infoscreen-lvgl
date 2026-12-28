import { startSession } from './session.mjs';

const paths = {
    sun: 'M17 12a5 5 0 1 1-10 0 5 5 0 1 1 10 0ZM12 2v2m0 16v2M2 12h2m16 0h2M5 5l1.4 1.4m11.2 11.2L19 19M5 19l1.4-1.4M17.6 6.4 19 5',
    moon: 'M20.7 14A9 9 0 0 1 10 3.3 9 9 0 1 0 20.7 14Z',
    expand: 'M4 9V4h5m6 0h5v5m0 6v5h-5M9 20H4v-5',
    contract: 'M9 4v5H4m16 0h-5V4m0 16v-5h5M4 15h5v5',
    arrow: 'M12 20V4m-7 7 7-7 7 7',
    keyboard: 'M4 5h16a2 2 0 0 1 2 2v10a2 2 0 0 1-2 2H4a2 2 0 0 1-2-2V7a2 2 0 0 1 2-2ZM6 9h1m4 0h1m4 0h1M6 12h1m4 0h1m4 0h1M8 15h8',
    chevron: 'm7 10 5 5 5-5',
};

function icon(name) {
    return `<svg viewBox="0 0 24 24" aria-hidden="true"><path d="${paths[name]}"/></svg>`;
}

const pad = [
    ['menu', '首页', 'Home'], ['up', '向上', '↑'], ['back', '返回', 'Esc'],
    ['left', '向左', '←'], ['ok', '确认', 'Enter'], ['right', '向右', '→'],
    ['call', '拨号', 'C'], ['down', '向下', '↓'], ['power', '电源', '空格'],
    ['voldown', '音量−', '−'], ['hotspot', '热点', 'H'], ['volup', '音量＋', '+']
];

function key([name, label, hint]) {
    const arrow = ['up', 'right', 'down', 'left'].includes(name);
    return `<button type="button" data-key="${name}" title="${hint || name}" aria-label="${label || name}"
        class="btn cbi-button${name === 'ok' ? ' cbi-button-apply' : ''}">${arrow ? icon('arrow') : label || name}</button>`;
}

const template = document.createElement('template');
template.innerHTML = `
    <link rel="stylesheet" href="${new URL('./panel.css', import.meta.url)}">
    <div class="e5-head">
        <h2>远程控制</h2>
        <span class="e5-state" role="status">连接中</span>
        <span class="e5-display" role="status" hidden></span>
        <button type="button" class="btn cbi-button e5-zoom">${icon('expand')}网页全屏</button>
    </div>
    <div class="e5-body">
        <div class="e5-screen">
            <canvas width="320" height="480" tabindex="0" aria-label="E5触控屏"></canvas>
            <div class="e5-notice" hidden>
                <span role="alert"></span>
                <button class="btn cbi-button" type="button">重新连接</button>
            </div>
        </div>
        <div class="e5-keys" role="group" aria-label="设备按键">
            <div class="e5-pad">${pad.map(key).join('')}</div>
            <button class="btn cbi-button e5-more" type="button" aria-expanded="false">更多按键${icon('chevron')}</button>
            <button class="btn cbi-button e5-numbers" type="button" aria-expanded="false">${icon('keyboard')}数字键盘${icon('chevron')}</button>
            <div class="e5-digits" hidden>${[...'123456789*0#'].map(n => key([n])).join('')}</div>
        </div>
    </div>`;

class RemotePanel extends HTMLElement {
    connectedCallback() {
        this.replaceChildren(template.content.cloneNode(true));
        const find = selector => this.querySelector(selector);
        const canvas = find('canvas');
        const zoom = find('.e5-zoom');
        const more = find('.e5-more');
        const digits = find('.e5-digits');
        const numbers = find('.e5-numbers');
        const state = find('.e5-state');
        const display = find('.e5-display');
        const notice = find('.e5-notice');
        const controller = new AbortController();
        const { signal } = controller;
        this.controller = controller;

        more.onclick = () => more.setAttribute('aria-expanded', find('.e5-pad').classList.toggle('open'));
        numbers.onclick = () => {
            digits.hidden = !digits.hidden;
            numbers.setAttribute('aria-expanded', !digits.hidden);
        };

        const showFull = active => {
            this.classList.toggle('e5-full', active);
            zoom.innerHTML = active ? icon('contract') + '退出全屏' : icon('expand') + '网页全屏';
            canvas.focus({ preventScroll: true });
        };
        zoom.onclick = () => showFull(!this.classList.contains('e5-full'));
        document.addEventListener('keydown', event => {
            if (event.key === 'Escape' && this.classList.contains('e5-full')) {
                event.preventDefault();
                showFull(false);
            }
        }, { signal });

        const connect = () => {
            this.stop?.();
            state.textContent = '连接中';
            state.dataset.state = 'connecting';
            display.hidden = true;
            notice.hidden = true;
            const endpoint = new URL('/e5-remote/ws', location.href);
            endpoint.protocol = location.protocol === 'https:' ? 'wss:' : 'ws:';
            const params = new URLSearchParams(location.search);
            for (const name of ['page', 'size', 'window']) {
                if (params.has(name)) endpoint.searchParams.set(name, params.get(name));
            }
            this.stop = startSession(this, endpoint, (backlight, error) => {
                if (error || state.dataset.state !== 'connected') {
                    state.dataset.state = error ? 'error' : 'connected';
                    state.textContent = error ? '未连接' : '已连接';
                }
                display.hidden = !!error;
                if (error) {
                    notice.querySelector('span').textContent = error;
                    notice.hidden = false;
                } else {
                    const on = backlight === 'on';
                    display.classList.toggle('off', !on);
                    const hint = backlight === 'cut' ? '按音量＋恢复亮屏' : '仍可远程操作';
                    display.innerHTML = on
                        ? icon('sun') + '<span><strong>设备已亮屏</strong>，操作会同步显示</span>'
                        : icon('moon') + `<span><strong>设备已熄屏</strong>，${hint}</span>`;
                }
            });
        };
        find('.e5-notice button').onclick = connect;
        window.addEventListener('pagehide', () => this.stop(), { signal });
        window.addEventListener('pageshow', event => {
            if (event.persisted) connect();
        }, { signal });
        connect();
    }

    disconnectedCallback() {
        this.controller.abort();
        this.stop();
    }
}

customElements.define('e5-remote', RemotePanel);
