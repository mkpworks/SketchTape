'use strict';
// Shared recording player for the library explorer and the editor page.
// The Audio Unit tape view stays a native JUCE player: WebKit cannot host that
// component, and the plug-in transport must keep driving the live Preview engine.
// This module is the one playback surface both web hosts mount.

(function () {
  const call = (operation, args) => window.libraryApi(operation, args);
  const clock = (seconds) => {
    const s = Math.max(0, Math.floor(Number(seconds) || 0));
    const h = Math.floor(s / 3600);
    const m = Math.floor((s % 3600) / 60);
    const r = s % 60;
    const body = `${m}:${String(r).padStart(2, '0')}`;
    return h > 0 ? `${h}:${String(m).padStart(2, '0')}:${String(r).padStart(2, '0')}` : body;
  };

  function Player() {
    this.token = 0;
    this.recording = null;
    this.markers = [];
    this.peaks = [];
    this.duration = 0;
    this.position = 0;
    this.playing = false;
    this.loop = false;
    this.ready = false;
    this.view = { start: 0, width: 1 };
    this.cache = new Map();
    this.options = { compact: true, showIdentity: true, onEdit: null, onTick: null };
    this.root = null;
    this.timer = 0;
    this.error = '';
    this.useLibraryAdapter();
  }

  Player.prototype.useLibraryAdapter = function () {
    const bridge = (operation, args) => window.libraryApi(operation, args);
    this.adapter = {
      play: (args) => bridge('play', args),
      control: (action, extra) => bridge('playback', Object.assign({ action }, extra || {})),
      placeMarker: (args) => bridge('placeMarker', args),
      stepMarker: (args) => bridge('stepMarker', args),
    };
  };

  Player.prototype.applyRecording = function (recording) {
    if (!recording || recording.id !== this.recording?.id) return;
    this.recording = Object.assign({}, this.recording, recording);
    if (Number(recording.duration) > 0) this.duration = Number(recording.duration);
    this.renderIdentity();
  };

  Player.prototype.attach = function (host, options) {
    this.options = Object.assign({ compact: true, showIdentity: true, onEdit: null }, options || {});
    if (!this.root) this.root = this.build();
    host.replaceChildren(this.root);
    this.root.classList.toggle('compact', !!this.options.compact);
    this.root.querySelector('.player-identity').hidden = !this.options.showIdentity;
    this.resize();
    this.paint();
  };

  Player.prototype.build = function () {
    const root = document.createElement('section');
    root.className = 'sketch-player';
    root.innerHTML = `
      <div class="player-identity">
        <div class="player-title-row">
          <h2 class="player-title">No recording selected</h2>
          <button type="button" class="player-edit" aria-label="Edit recording">Edit</button>
          <button type="button" class="player-copy" aria-label="Copy recording ID">Copy ID</button>
        </div>
        <p class="player-meta"></p>
      </div>
      <p class="player-error" role="alert" hidden></p>
      <div class="player-transport" role="toolbar" aria-label="Playback">
        <button type="button" data-act="play" aria-label="Play"><span class="icon-play" aria-hidden="true"></span></button>
        <button type="button" data-act="pause" aria-label="Pause"><span class="icon-pause" aria-hidden="true"></span></button>
        <button type="button" data-act="stop" aria-label="Stop"><span class="icon-stop" aria-hidden="true"></span></button>
        <button type="button" data-act="loop" aria-label="Loop playback" aria-pressed="false">Loop</button>
        <button type="button" data-act="prev" aria-label="Previous marker">Previous</button>
        <button type="button" data-act="next" aria-label="Next marker">Next</button>
        <button type="button" data-act="mark" aria-label="Add marker at playhead">Mark</button>
        <button type="button" data-act="undo" aria-label="Undo marker edit">Undo</button>
        <button type="button" data-act="redo" aria-label="Redo marker edit">Redo</button>
        <span class="player-clock" aria-live="polite">—</span>
      </div>
      <canvas class="player-wave" aria-label="Recording waveform with markers"></canvas>
      <canvas class="player-overview" aria-label="Waveform overview"></canvas>`;
    root.addEventListener('click', (event) => {
      const button = event.target.closest('button');
      if (!button || !root.contains(button)) return;
      const act = button.dataset.act;
      if (act) this.action(act);
      else if (button.classList.contains('player-edit')) this.options.onEdit?.(this.recording);
      else if (button.classList.contains('player-copy')) this.copyId();
    });
    const wave = () => root.querySelector('.player-wave');
    const overview = () => root.querySelector('.player-overview');
    root.querySelector('.player-wave').addEventListener('pointerdown', (event) => {
      const fraction = this.eventFraction(event, wave(), true);
      this.seekFraction(fraction);
    });
    root.querySelector('.player-overview').addEventListener('pointerdown', (event) => {
      const fraction = this.eventFraction(event, overview(), false);
      this.view = { start: Math.max(0, Math.min(0.85, fraction - this.view.width / 2)), width: this.view.width };
      this.paint();
    });
    return root;
  };

  Player.prototype.eventFraction = function (event, canvas, inView) {
    const rect = canvas.getBoundingClientRect();
    const x = Math.min(1, Math.max(0, (event.clientX - rect.left) / Math.max(1, rect.width)));
    if (!inView) return x;
    return this.view.start + x * this.view.width;
  };

  Player.prototype.currentId = function () {
    return this.recording?.id || '';
  };

  Player.prototype.load = async function (id, neighbors) {
    const token = ++this.token;
    if (!id) return;
    if (this.recording?.id === id && this.ready) {
      this.preload(neighbors);
      return;
    }
    if (this.recording?.id && this.recording.id !== id) await this.stopAudio();
    this.ready = false;
    this.error = '';
    this.position = 0;
    this.playing = false;
    this.showError('');
    this.setClock(null, null, true);
    try {
      const recording = (await call('getRecording', { id })).recording;
      if (token !== this.token) return;
      this.recording = recording;
      this.duration = Number(recording.duration) || 0;
      const cached = this.cache.get(id);
      const waveform = cached || await call('getWaveform', { id });
      if (token !== this.token) return;
      this.remember(id, waveform);
      this.peaks = waveform.peaks || [];
      const markerResult = await call('getMarkers', { id });
      if (token !== this.token) return;
      this.markers = markerResult.markers || [];
      this.view = { start: 0, width: 1 };
      this.ready = true;
      this.renderIdentity();
      this.paint();
      this.preload(neighbors);
    } catch (error) {
      if (token !== this.token) return;
      this.ready = false;
      this.showError(String(error));
    }
  };

  Player.prototype.remember = function (id, waveform) {
    this.cache.delete(id);
    this.cache.set(id, waveform);
    while (this.cache.size > 12) this.cache.delete(this.cache.keys().next().value);
  };

  Player.prototype.preload = function (ids) {
    for (const id of ids || []) {
      if (!id || this.cache.has(id)) continue;
      call('getWaveform', { id }).then((waveform) => this.remember(id, waveform)).catch(() => {});
    }
  };

  Player.prototype.renderIdentity = function () {
    if (!this.root) return;
    const recording = this.recording;
    const title = recording ? (window.libraryHumanTitle ? window.libraryHumanTitle(recording, 'recording') : (recording.title || 'Untitled recording')) : 'No recording selected';
    this.root.querySelector('.player-title').textContent = title;
    const bpm = recording?.musicalContext?.initialTempo;
    const parts = [];
    if (recording?.projectName) parts.push(recording.projectName);
    if (recording?.missing) parts.push('Unavailable');
    else if (this.duration > 0) parts.push(clock(this.duration));
    if (bpm) parts.push(`${Math.round(bpm)} BPM`);
    this.root.querySelector('.player-meta').textContent = parts.join(' · ');
    this.setClock(this.position, this.duration, false);
  };

  Player.prototype.setClock = function (position, duration, loading) {
    const el = this.root?.querySelector('.player-clock');
    if (!el) return;
    if (loading) {
      el.textContent = 'Loading…';
      return;
    }
    if (!this.recording) {
      el.textContent = '—';
      return;
    }
    if (this.recording.missing) {
      el.textContent = 'Unavailable';
      return;
    }
    const total = Number(duration);
    if (!(total > 0)) {
      el.textContent = 'Duration unavailable';
      return;
    }
    el.textContent = `${clock(position || 0)} / ${clock(total)}`;
  };

  Player.prototype.showError = function (text) {
    this.error = text || '';
    const el = this.root?.querySelector('.player-error');
    if (!el) return;
    el.hidden = !this.error;
    el.textContent = this.error;
  };

  Player.prototype.resize = function () {
    if (!this.root) return;
    for (const name of ['.player-wave', '.player-overview']) {
      const canvas = this.root.querySelector(name);
      const rect = canvas.getBoundingClientRect();
      const width = Math.max(320, Math.floor(rect.width || canvas.clientWidth || 640));
      const height = name === '.player-overview' ? 28 : (this.options.compact ? 84 : 150);
      if (canvas.width !== width || canvas.height !== height) {
        canvas.width = width;
        canvas.height = height;
      }
    }
  };

  Player.prototype.paint = function () {
    if (!this.root) return;
    this.resize();
    this.paintWave(this.root.querySelector('.player-wave'), true);
    this.paintWave(this.root.querySelector('.player-overview'), false);
    this.setClock(this.position, this.duration, false);
    this.options.onTick?.(this);
  };

  Player.prototype.paintWave = function (canvas, main) {
    const ctx = canvas.getContext('2d');
    const w = canvas.width, h = canvas.height;
    ctx.clearRect(0, 0, w, h);
    ctx.fillStyle = '#111619';
    ctx.fillRect(0, 0, w, h);
    const start = main ? this.view.start : 0;
    const span = main ? this.view.width : 1;
    const peaks = this.peaks;
    ctx.strokeStyle = '#98dbc4';
    ctx.beginPath();
    const mid = h * (main ? 0.62 : 0.55);
    for (let x = 0; x < w; x++) {
      const fraction = start + (x / Math.max(1, w - 1)) * span;
      const index = Math.min(peaks.length - 1, Math.max(0, Math.floor(fraction * Math.max(1, peaks.length - 1))));
      const [low, high] = peaks[index] || [0, 0];
      ctx.moveTo(x, mid - Math.min(1, high) * mid * 0.8);
      ctx.lineTo(x, mid - Math.max(-1, low) * mid * 0.8);
    }
    ctx.stroke();
    const rate = this.recording?.sampleRate || 48000;
    for (const marker of this.markers) {
      const fraction = this.duration > 0 ? (marker.frame / rate) / this.duration : 0;
      if (main && (fraction < start || fraction > start + span)) continue;
      const x = main ? ((fraction - start) / span) * w : fraction * w;
      ctx.fillStyle = '#e5be60';
      ctx.fillRect(x - 1, 4, 2, h - 8);
      if (main && marker.name) {
        ctx.font = '12px -apple-system, BlinkMacSystemFont, sans-serif';
        ctx.fillStyle = '#edf0f3';
        ctx.fillText(marker.name, x + 4, 14);
      }
    }
    if (this.duration > 0) {
      const play = this.position / this.duration;
      if (!main || (play >= start && play <= start + span)) {
        const x = main ? ((play - start) / span) * w : play * w;
        ctx.strokeStyle = '#70d8ff';
        ctx.beginPath();
        ctx.moveTo(x, 0);
        ctx.lineTo(x, h);
        ctx.stroke();
      }
    }
    if (!main && main !== undefined) {
      ctx.strokeStyle = '#9ad5bc';
      ctx.strokeRect(this.view.start * w, 1, Math.max(8, this.view.width * w), h - 2);
    }
  };

  Player.prototype.action = function (act) {
    if (act === 'play') return this.play();
    if (act === 'pause') return this.pause();
    if (act === 'stop') return this.stopAudio();
    if (act === 'loop') return this.setLoop(!this.loop);
    if (act === 'prev') return this.stepMarker(-1);
    if (act === 'next') return this.stepMarker(1);
    if (act === 'mark') return this.placeMarker();
    if (act === 'undo') return this.stepHistory(false);
    if (act === 'redo') return this.stepHistory(true);
  };

  Player.prototype.play = async function () {
    if (!this.recording?.id || this.recording.missing) return;
    try {
      const result = await this.adapter.play({ id: this.recording.id, seconds: this.position, autostart: true });
      this.playing = true;
      if (result?.duration > 0) this.duration = result.duration;
      this.showError('');
      this.poll();
    } catch (error) {
      this.playing = false;
      this.showError(this.explain(error));
    }
  };

  Player.prototype.pause = async function () {
    try {
      const result = await this.adapter.control('pause');
      this.playing = false;
      this.position = result?.position ?? this.position;
      this.paint();
    } catch (error) {
      this.showError(this.explain(error));
    }
  };

  Player.prototype.stopAudio = async function () {
    this.playing = false;
    clearInterval(this.timer);
    try { await this.adapter.control('stop'); } catch (_) {}
    this.position = 0;
    this.paint();
  };

  Player.prototype.setLoop = async function (enabled) {
    this.loop = enabled;
    const button = this.root?.querySelector('[data-act="loop"]');
    if (button) button.setAttribute('aria-pressed', enabled ? 'true' : 'false');
    try { await this.adapter.control('loop', { enabled }); } catch (error) { this.showError(this.explain(error)); }
  };

  Player.prototype.seekFraction = async function (fraction) {
    if (!(this.duration > 0)) return;
    const seconds = Math.max(0, Math.min(this.duration, fraction * this.duration));
    this.position = seconds;
    this.paint();
    try {
      await this.adapter.control('seek', { seconds });
    } catch (error) {
      this.showError(this.explain(error));
    }
  };

  Player.prototype.stepMarker = function (direction) {
    if (!this.markers.length || !(this.duration > 0)) return;
    const rate = this.recording?.sampleRate || 48000;
    const times = this.markers.map((marker) => marker.frame / rate).sort((a, b) => a - b);
    const next = direction > 0
      ? times.find((time) => time > this.position + 0.05)
      : [...times].reverse().find((time) => time < this.position - 0.05);
    if (next != null) this.seekFraction(next / this.duration);
  };

  Player.prototype.placeMarker = async function () {
    if (!this.ready || !this.recording?.id || !(this.recording.sampleRate > 0)) return;
    const frame = Math.round(this.position * this.recording.sampleRate);
    try {
      const result = await this.adapter.placeMarker({
        id: this.recording.id,
        frame,
        markerCount: this.markers.length,
      });
      if (this.recording?.id !== result.recordingId && result.recordingId) return;
      this.markers = result.markers || this.markers;
      this.paint();
    } catch (error) {
      this.showError(String(error));
      const fresh = await call('getMarkers', { id: this.recording.id }).catch(() => null);
      if (fresh) {
        this.markers = fresh.markers || [];
        this.paint();
      }
    }
  };

  Player.prototype.stepHistory = async function (redo) {
    if (!this.recording?.id) return;
    try {
      const result = await this.adapter.stepMarker({
        id: this.recording.id,
        redo,
        markerCount: this.markers.length,
      });
      this.markers = result.markers || [];
      this.paint();
    } catch (error) {
      this.showError(String(error));
    }
  };

  Player.prototype.poll = function () {
    clearInterval(this.timer);
    this.timer = setInterval(async () => {
      if (!this.playing) return;
      try {
        const state = await this.adapter.control('poll');
        this.position = state.position || 0;
        if (state.duration > 0) this.duration = state.duration;
        this.playing = !!state.playing;
        if (this.loop && this.duration > 0 && this.position >= this.duration - 0.05) this.position = 0;
        this.paint();
        if (!this.playing) clearInterval(this.timer);
      } catch (_) {}
    }, 250);
  };

  Player.prototype.copyId = async function () {
    const id = this.recording?.id;
    if (!id) return;
    let ok = false;
    try {
      if (navigator.clipboard?.writeText) {
        await navigator.clipboard.writeText(id);
        ok = true;
      }
    } catch (_) {}
    if (!ok) {
      try {
        const area = document.createElement('textarea');
        area.value = id;
        area.setAttribute('aria-hidden', 'true');
        document.body.append(area);
        area.select();
        ok = document.execCommand('copy');
        area.remove();
      } catch (_) {
        ok = false;
      }
    }
    if (ok) window.libraryToast?.('ID copied');
    else this.showError('Could not copy the recording ID. Copy it from the editing page and try again.');
  };

  Player.prototype.explain = function (error) {
    const text = String(error || 'Playback failed');
    if (/final/i.test(text)) return 'This recording cannot play until it is finalized. Stop the take in the plug-in, then try again.';
    if (/permission|denied/i.test(text)) return 'Playback was blocked. Check that this Mac can open the recording, then try again.';
    return text;
  };

  Player.prototype.toggle = function () {
    if (this.playing) this.pause();
    else this.play();
  };

  window.sketchPlayer = new Player();
})();
