import { createRenderer } from './renderer.mjs';

const shortcuts = {
    arrowup: 'up', arrowdown: 'down', arrowleft: 'left', arrowright: 'right',
    enter: 'ok', escape: 'back', backspace: 'back', home: 'menu', ' ': 'power',
    c: 'call', h: 'hotspot', '+': 'volup', '=': 'volup', '-': 'voldown',
};

export function startSession(panel, endpoint, update) {
    const controller = new AbortController();
    const { signal } = controller;
    const canvas = panel.querySelector('canvas');
    const context = canvas.getContext('2d');
    const buttons = new Map();
    const held = new Map();
    let lastBacklight;
    let touch;
    let socket;
    let renderer;
    let imageData;
    let frameId = null;

    function send(command) {
        if (socket?.readyState === WebSocket.OPEN) socket.send(command);
    }

    function press(id, name) {
        if (![...held.values()].includes(name)) {
            send(`key ${name} 1`);
            buttons.get(name).classList.add('pressed');
        }
        held.set(id, name);
    }

    function release(id) {
        const name = held.get(id);
        held.delete(id);
        if (name && ![...held.values()].includes(name)) {
            send(`key ${name} 0`);
            buttons.get(name).classList.remove('pressed');
        }
    }

    for (const button of panel.querySelectorAll('[data-key]')) {
        const name = button.dataset.key;
        button.disabled = true;
        button.onpointerdown = event => {
            if (event.button !== 0) return;
            event.preventDefault();
            button.setPointerCapture(event.pointerId);
            press(event.pointerId, name);
        };
        button.onlostpointercapture = event => release(event.pointerId);
        button.onclick = event => {
            if (event.detail === 0) {
                press(button, name);
                release(button);
            }
        };
        buttons.set(name, button);
    }

    window.addEventListener('keydown', event => {
        if (lastBacklight == null || signal.aborted || event.defaultPrevented) return;
        if (event.key === 'Escape' && panel.classList.contains('e5-full')) return;
        const digit = /^[0-9*#]$/.test(event.key);
        if (event.target !== canvas && event.target !== document.body && !(digit && panel.contains(event.target)))
            return;
        if (event.metaKey || event.ctrlKey || event.altKey) return;
        const key = event.key.toLowerCase();
        const name = digit ? key : shortcuts[key];
        if (!buttons.has(name)) return;
        event.preventDefault();
        if (!event.repeat) press(event.code, name);
    }, { signal });
    window.addEventListener('keyup', event => release(event.code), { signal });

    function pixel(offset, length, pixels) {
        return Math.max(0, Math.min(pixels - 1, Math.floor(offset * pixels / length)));
    }

    function sendPointer(position, down, elapsed) {
        send(`pointer ${position} ${down} ${Math.max(0, Math.round(elapsed))}`);
    }

    function pointer(event, down) {
        const rect = canvas.getBoundingClientRect();
        const x = pixel(event.clientX - rect.left, rect.width, canvas.width);
        const y = pixel(event.clientY - rect.top, rect.height, canvas.height);
        const position = `${x} ${y}`;
        const start = touch?.start ?? event.timeStamp;
        sendPointer(position, down, event.timeStamp - start);
        touch = down ? { id: event.pointerId, position, start } : null;
    }

    canvas.oncontextmenu = event => event.preventDefault();
    canvas.onpointerdown = event => {
        if (lastBacklight == null || signal.aborted) return;
        if (event.button !== 2 && (event.button !== 0 || touch)) return;
        canvas.focus({ preventScroll: true });
        canvas.setPointerCapture(event.pointerId);
        if (event.button === 2) press(event.pointerId, 'back');
        else pointer(event, 1);
    };
    canvas.onpointermove = event => {
        if (event.pointerId === touch?.id) pointer(event, 1);
    };
    canvas.onpointerup = event => {
        if (event.pointerId === touch?.id) pointer(event, 0);
    };
    function cancelTouch() {
        if (touch) sendPointer(touch.position, 0, performance.now() - touch.start);
        touch = null;
    }
    canvas.onlostpointercapture = event => {
        if (event.pointerId === touch?.id) cancelTouch();
        release(event.pointerId);
    };
    window.addEventListener('blur', () => {
        cancelTouch();
        for (const id of held.keys()) release(id);
    }, { signal });

    function stop() {
        controller.abort();
        for (const button of buttons.values()) {
            button.disabled = true;
            button.classList.remove('pressed');
        }
        if (frameId !== null) cancelAnimationFrame(frameId);
        imageData = null;
        renderer = null;
        if (socket) {
            socket.onmessage = socket.onopen = socket.onclose = null;
            socket.close();
            socket = null;
        }
        context.clearRect(0, 0, canvas.width, canvas.height);
    }

    function fail(message) {
        stop();
        update(null, message);
    }

    function schedulePaint() {
        if (frameId === null && !signal.aborted) frameId = requestAnimationFrame(flush);
    }

    canvas.oncontextrestored = () => {
        if (!imageData) return;
        imageData = null;
        schedulePaint();
    };

    function flush() {
        frameId = null;
        try {
            const { width, height, data, backlight, dirty } = renderer.present();
            if (!imageData || dirty) {
                if (canvas.width !== width) canvas.width = width;
                if (canvas.height !== height) canvas.height = height;
                if (imageData?.data !== data) {
                    imageData = new ImageData(data, width, height);
                    context.putImageData(imageData, 0, 0);
                } else {
                    context.putImageData(imageData, 0, 0, ...dirty);
                }
            }
            if (backlight !== lastBacklight) {
                if (lastBacklight == null) {
                    panel.style.setProperty('--e5-aspect', width / height);
                    for (const button of buttons.values()) button.disabled = false;
                }
                lastBacklight = backlight;
                update(backlight);
            }
        } catch (error) {
            console.error(error);
            fail('画面渲染失败');
        }
    }

    async function connect() {
        const response = await fetch(new URL('./renderer.wasm', import.meta.url), { signal });
        if (!response.ok) return fail('无法加载WASM渲染器');
        renderer = await createRenderer(await response.arrayBuffer());
        if (signal.aborted) return;
        const auth = await panel.connectDevice?.(signal);
        if (signal.aborted) return;
        if (auth) {
            endpoint.port = auth.port;
            endpoint.search = '';
        }
        socket = new WebSocket(endpoint);
        socket.binaryType = 'arraybuffer';
        socket.onopen = () => {
            if (auth) socket.send(auth.ticket);
        };
        socket.onclose = event => fail(event.code === 4001 ? '已有其他用户在控制设备' : '连接已断开');
        socket.onmessage = event => {
            try {
                // Keep every delta, even when a background tab suspends paint callbacks.
                renderer.apply(new Uint8Array(event.data));
                schedulePaint();
            } catch (error) {
                console.error(error);
                fail('画面渲染失败');
            }
        };
    }

    connect().catch(error => {
        if (signal.aborted) return;
        console.error(error);
        fail('无法连接到信息屏');
    });
    return stop;
}
