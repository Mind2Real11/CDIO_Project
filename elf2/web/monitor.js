'use strict';

const byId = id => document.getElementById(id);
const video = byId('video');
const overlay = byId('overlay');
const videoStage = byId('video-stage');
const context = overlay.getContext('2d');
const videoMessage = byId('video-message');
const localMonitor = document.body.dataset.access === 'local';
const timeFormat = new Intl.DateTimeFormat('zh-CN', {
    hour: '2-digit', minute: '2-digit', second: '2-digit', hour12: false
});
const results = {
    sending: '正在发送',
    waiting_for_reset: '等待舵机回到 90°',
    accepted: 'ESP32 已接收',
    opening: '正在转向开锁位',
    holding: '正在保持开锁位',
    resetting: '正在复位',
    complete: '舵机动作完成',
    timeout: '未收到完成回执',
    offline: 'ESP32 离线',
    unconfigured: '开锁链路未配置',
    fault: '舵机控制故障',
    authentication_failed: '设备认证失败',
    rejected: 'ESP32 拒绝指令',
    busy: '舵机正在执行其他动作',
    stale: '识别已过期',
    no_match: '未触发'
};

let csrf = '';
let generation = 0;
let cameraFresh = false;
let visibleFaces = [];
let eventFingerprint = '';
let nextVideoAttempt = 0;

function badge(id, text, tone = '') {
    const node = byId(id);
    if (node.textContent !== text) node.textContent = text;
    node.dataset.tone = tone;
}

function timeLabel(stamp) {
    return Number.isFinite(stamp) && stamp > 0 ? timeFormat.format(new Date(stamp)) : '—';
}

async function api(path, payload) {
    const headers = {};
    const options = {headers, credentials: 'same-origin', cache: 'no-store'};
    if (csrf) headers['X-CSRF-Token'] = csrf;
    if (payload !== undefined) {
        headers['Content-Type'] = 'application/json';
        options.method = 'POST';
        options.body = JSON.stringify(payload);
    }
    const response = await fetch(path, options);
    const data = await response.json();
    if (!response.ok || data.ok === false) {
        const error = new Error(data.error || '板端服务暂时不可用');
        error.status = response.status;
        throw error;
    }
    return data;
}

function drawFaces() {
    const {width, height} = videoStage.getBoundingClientRect();
    if (!width || !height) return;
    const scale = window.devicePixelRatio || 1;
    const pixelWidth = Math.round(width * scale);
    const pixelHeight = Math.round(height * scale);
    if (overlay.width !== pixelWidth || overlay.height !== pixelHeight) {
        overlay.width = pixelWidth;
        overlay.height = pixelHeight;
    }
    context.setTransform(scale, 0, 0, scale, 0, 0);
    context.clearRect(0, 0, width, height);
    if (!cameraFresh || !video.naturalWidth) return;

    const imageRatio = video.naturalWidth / video.naturalHeight;
    const imageWidth = Math.min(width, height * imageRatio);
    const imageHeight = imageWidth / imageRatio;
    const left = (width - imageWidth) / 2;
    const top = (height - imageHeight) / 2;
    context.lineWidth = 2;
    context.font = '600 13px system-ui, sans-serif';
    for (const face of visibleFaces) {
        if (![face.x, face.y, face.w, face.h].every(Number.isFinite)) continue;
        const x = left + face.x * imageWidth;
        const y = top + face.y * imageHeight;
        const color = face.matched ? '#83e6b6' : '#ffb098';
        context.strokeStyle = color;
        context.strokeRect(x, y, face.w * imageWidth, face.h * imageHeight);
        const label = face.matched ? face.name || '匹配' : '未匹配';
        const labelWidth = Math.min(imageWidth, context.measureText(label).width + 12);
        const labelX = Math.min(x, left + imageWidth - labelWidth);
        const labelY = Math.max(top, y - 23);
        context.fillStyle = color;
        context.fillRect(labelX, labelY, labelWidth, 22);
        context.fillStyle = '#152927';
        context.fillText(label, labelX + 6, labelY + 15, labelWidth - 12);
    }
}

function updateVideo(fresh, message) {
    cameraFresh = fresh;
    videoMessage.textContent = message || '正在连接摄像头';
    videoMessage.hidden = fresh && video.naturalWidth > 0;
    if (!fresh) {
        video.removeAttribute('src');
    } else if (!video.hasAttribute('src') && Date.now() >= nextVideoAttempt) {
        video.src = '/api/monitor/stream';
    }
    drawFaces();
}

function renderEvents(events) {
    const fingerprint = JSON.stringify(events);
    if (fingerprint === eventFingerprint) return;
    eventFingerprint = fingerprint;
    const body = byId('events');
    const rows = [];
    for (const event of events) {
        const row = document.createElement('tr');
        for (const value of [timeLabel(event.time), event.name || '未匹配',
            event.matched ? '通过' : '未通过', results[event.result] || '等待回执']) {
            row.insertCell().textContent = value;
        }
        rows.push(row);
    }
    if (!rows.length) {
        const row = document.createElement('tr');
        const cell = row.insertCell();
        cell.colSpan = 4;
        cell.textContent = '暂无事件';
        rows.push(row);
    }
    body.replaceChildren(...rows);
}

function render(state) {
    const fresh = state.frame_age_ms >= 0 && state.frame_age_ms <= 1600;
    const recognition = state.recognition || {};
    const recognized = fresh && state.face_available &&
        state.recognition_age_ms >= 0 && state.recognition_age_ms <= 1400;
    visibleFaces = recognized && Array.isArray(recognition.faces) ? recognition.faces : [];
    let message = '等待人脸';
    let tone = '';
    const singleMatch = visibleFaces.length === 1 && visibleFaces[0].matched;
    if (!fresh) {
        message = '等待画面';
    } else if (!state.face_available) {
        message = '识别引擎不可用';
        tone = 'bad';
    } else if (recognized && (recognition.enrolling || recognition.enroll_result)) {
        message = '人脸录入中';
    } else if (visibleFaces.length > 1) {
        message = '检测到多人';
        tone = 'bad';
    } else if (visibleFaces.length === 1) {
        message = singleMatch ? '识别通过' : '识别未通过';
        tone = singleMatch ? 'good' : 'bad';
    }
    badge('elf2-status', 'ELF2 · 在线', 'good');
    badge('recognition-status', message, tone);
    byId('person').textContent = singleMatch ? visibleFaces[0].name || '—' : '—';
    byId('recognition-time').textContent = visibleFaces.length ? timeLabel(recognition.timestamp) : '—';
    updateVideo(fresh, state.camera_error || '等待摄像头画面');

    const door = state.door || {};
    const espOnline = door.connection === 'online';
    const hasFault = espOnline && door.device_phase === 'fault';
    const espText = hasFault ? '舵机故障' : espOnline ? '在线' :
        door.connection === 'unconfigured' ? '未配置' : '离线';
    badge('esp-status', 'ESP32 · ' + espText, espOnline && !hasFault ? 'good' : 'bad');
    const events = Array.isArray(door.events) ? door.events : [];
    const latest = events[0];
    byId('door-result').textContent = latest ? results[latest.result] || '等待回执' :
        hasFault ? results.fault : espOnline ? '等待识别' : espText;
    byId('door-time').textContent = latest ? timeLabel(latest.time) : '—';
    renderEvents(events);
}

async function poll(activeGeneration) {
    if ((!csrf && !localMonitor) || activeGeneration !== generation) return;
    try {
        const state = await api('/api/monitor/state');
        if (activeGeneration === generation) render(state);
    } catch (error) {
        if (activeGeneration !== generation) return;
        if (error.status === 401 && !localMonitor) {
            stopMonitoring('登录已过期，请重新登录。');
            return;
        }
        badge('elf2-status', 'ELF2 · 连接中断', 'bad');
        badge('esp-status', 'ESP32 · 状态未知');
        badge('recognition-status', '等待画面');
        byId('door-result').textContent = '等待板端恢复';
        byId('person').textContent = '—';
        byId('recognition-time').textContent = '—';
        visibleFaces = [];
        updateVideo(false, '板端连接已断开，正在重连');
    }
    if (activeGeneration === generation) setTimeout(() => poll(activeGeneration), 400);
}

function startMonitoring() {
    byId('login-panel').hidden = true;
    byId('monitor-content').hidden = false;
    byId('logout').hidden = localMonitor;
    nextVideoAttempt = 0;
    poll(++generation);
}

function stopMonitoring(message = '') {
    generation += 1;
    csrf = '';
    visibleFaces = [];
    renderEvents([]);
    updateVideo(false);
    byId('monitor-content').hidden = true;
    byId('login-panel').hidden = false;
    byId('logout').hidden = true;
    byId('login-error').textContent = message;
}

byId('login-form').addEventListener('submit', async event => {
    event.preventDefault();
    const button = event.currentTarget.querySelector('button');
    const password = byId('password');
    button.disabled = true;
    byId('login-error').textContent = '';
    try {
        const session = await api('/api/login', {password: password.value});
        csrf = session.csrf;
        startMonitoring();
    } catch (error) {
        byId('login-error').textContent = error.message;
    } finally {
        password.value = '';
        button.disabled = false;
    }
});

byId('logout').addEventListener('click', async () => {
    try { await api('/api/logout', {}); } catch (_) { /* The session may have expired. */ }
    stopMonitoring();
});
video.addEventListener('load', () => {
    videoMessage.hidden = cameraFresh && video.naturalWidth > 0;
    drawFaces();
});
video.addEventListener('error', () => {
    if (!video.hasAttribute('src')) return;
    nextVideoAttempt = Date.now() + 2000;
    video.removeAttribute('src');
    videoMessage.textContent = '视频连接中断，正在重连';
    videoMessage.hidden = false;
    drawFaces();
});
new ResizeObserver(drawFaces).observe(videoStage);
if (localMonitor) startMonitoring();
