// SparkFun RockBLOCK 9604 Shield - Example21_9604_Satellite_SBD_WiFi_Gateway - web page script
// Talks to the ESP32-S3 over a WebSocket (/ws). Messages are JSON:
//   From the ESP32-S3: hello (this page's role, and the session token if it has the 'write' privileges),
//                      state (the shared state: RMC, status, waiting count, latest MT message, and whether any
//                      page has the 'write' privileges), reject, full
// When the 'write' page closes, the state says "writer":false. Each read only page then reconnects after a short
// random delay: the first new connection gets the 'write' privileges, and the others stay read only
//   To the ESP32-S3:   send (with the message), check. Both carry the session token
// The ESP32-S3 checks everything again: the disabled buttons are only for convenience.
'use strict';

(function () {
  var MO_MAX = 340;      // IRIDIUM_9604_SBD_MAX_MO_LENGTH: a text message is up to 340 characters (bytes)
  var MO_MAX_HEX = 680;  // A binary message is up to 680 HEX digits (340 bytes)
  var MT_MAX_HEX = 540;  // IRIDIUM_9604_SBD_MAX_MT_LENGTH (270 bytes), shown as ASCII-encoded hex
  var $ = function (id) { return document.getElementById(id); };

  var ws = null;
  var connected = false;
  var canWrite = false;   // This page has the 'write' privileges
  var token = '';
  var serverBusy = false; // An SBD session is in progress (from the ESP32-S3)
  var localBusy = false;  // A command has been sent: waiting for the ESP32-S3 to reply
  var rmc = { lat: '', ns: '', lon: '', ew: '' };
  var retryDelay = 2000;
  var reconnectTimer = null; // A read only page reconnects when the 'write' privileges are free
  var reconnecting = false;  // This page closed its own connection, to reconnect straight away
  var moTooLong = false;     // The message is text (not HEX digits) and longer than MO_MAX: it can not be sent

  function setBadge(text, cls) {
    var b = $('role');
    b.textContent = text;
    b.className = 'badge ' + cls;
  }

  function updateControls() {
    var write = connected && canWrite;
    var busy = serverBusy || localBusy;
    $('send').disabled = !write || busy || moTooLong;
    $('check').disabled = !write || busy;
    $('pasteLocation').disabled = !write || !rmc.lat || !rmc.lon;
    $('moText').readOnly = !write;
    if (!connected) {
      setBadge('Disconnected', 'badge-red');
    } else if (canWrite) {
      setBadge('You can send', 'badge-green');
      $('note').textContent = '';
    } else {
      setBadge('Read only', 'badge-grey');
      $('note').textContent = 'Another page has the ‘write’ privileges. This page is read only. ' +
        'When that page closes, one of the open pages will get the ‘write’ privileges automatically.';
    }
  }

  // Keep only printable ASCII, CR and LF: each character is then one byte
  function filterMessage() {
    var box = $('moText');
    var v = box.value;
    var f = v.replace(/[^\x20-\x7E\r\n]/g, '');
    var warning = '';
    if (f !== v) {
      var pos = box.selectionEnd - (v.length - f.length);
      box.value = f;
      if (pos >= 0) { box.selectionStart = box.selectionEnd = pos; }
      warning = 'Removed characters which can not be sent (only printable ASCII is allowed).';
    }
    if (box.value.length > MO_MAX_HEX) {
      box.value = box.value.substring(0, MO_MAX_HEX);
      warning = 'The message has been shortened to ' + MO_MAX_HEX + ' characters.';
    }
    // A message of only pairs of HEX digits (0-9, A-F) is sent as binary by the ESP32-S3 (the same rule):
    // up to 680 digits (340 bytes). Any other message is sent as text: up to 340 characters
    var v = box.value;
    var isHex = /^(?:[0-9A-F]{2})+$/.test(v);
    moTooLong = !isHex && (v.length > MO_MAX);
    if (moTooLong) {
      warning = 'Too long: text can be up to ' + MO_MAX + ' characters (binary: up to ' + MO_MAX_HEX + ' HEX digits).';
    }
    if (warning) { $('moWarning').textContent = warning; }
    $('moCount').textContent = v.length + ' / ' + (isHex ? MO_MAX_HEX : MO_MAX);
    $('moFormat').textContent = isHex ? 'Binary: ' + (v.length / 2) + ' / ' + MO_MAX + ' bytes,' : '';
    updateControls();
  }

  // Size a text box (rows) so it shows maxChars monospace characters without scrolling, at the current width.
  // (Both boxes use word-break: break-all, so each line is full.) Called at start-up and when the window is resized
  function sizeBox(id, maxChars) {
    var box = $(id);
    var cs = window.getComputedStyle(box);
    var probe = document.createElement('span');
    probe.style.fontFamily = cs.fontFamily;
    probe.style.fontSize = cs.fontSize;
    probe.style.position = 'absolute';
    probe.style.visibility = 'hidden';
    probe.style.whiteSpace = 'pre';
    probe.textContent = new Array(101).join('0'); // 100 characters
    document.body.appendChild(probe);
    var charWidth = probe.getBoundingClientRect().width / 100;
    document.body.removeChild(probe);
    var width = box.clientWidth - parseFloat(cs.paddingLeft) - parseFloat(cs.paddingRight);
    if (!(charWidth > 0) || !(width > 0)) { return; }
    var perLine = Math.max(1, Math.floor(width / charWidth));
    box.rows = Math.ceil(maxChars / perLine);
  }

  // Show the status, growing the STATUS box so the whole status is visible (it is often longer than one line)
  function setStatus(text) {
    var box = $('status');
    if (box.value !== text) { box.value = text; }
    fitStatus();
  }

  function fitStatus() {
    var box = $('status');
    box.style.height = 'auto';
    box.style.height = (box.scrollHeight + box.offsetHeight - box.clientHeight) + 'px';
  }

  function sizeBoxes() {
    sizeBox('moText', MO_MAX_HEX);
    sizeBox('mtText', MT_MAX_HEX);
    fitStatus();
  }

  function showState(s) {
    $('timeDate').textContent = 'Time: ' + (s.time || '--:--:--') + '  Date: ' + (s.date || '----/--/--');
    rmc.lat = s.lat ? s.lat : ''; rmc.ns = s.ns || '';
    rmc.lon = s.lon ? s.lon : ''; rmc.ew = s.ew || '';
    $('lat').textContent = 'Lat: ' + (rmc.lat ? rmc.lat + ' ' + rmc.ns : 'Not Available');
    $('lon').textContent = 'Lon: ' + (rmc.lon ? rmc.lon + ' ' + rmc.ew : 'Not Available');
    serverBusy = !!s.busy;
    localBusy = false;
    setStatus(s.status || '');
    $('waiting').textContent = (typeof s.waiting === 'number' && s.waiting >= 0) ? String(s.waiting) : 'Unknown';
    var mt = $('mtText');
    if (mt.value !== (s.mt || '')) { mt.value = s.mt || ''; }
    $('mtFormat').textContent = s.mt ? (s.mtHex ? '(ASCII-encoded hex)' : '(text)') : '';
    updateControls();

    // Nobody has the 'write' privileges: reconnect after a random delay (0.2 to 2 seconds), so the read only pages
    // do not all reconnect at once. If another page gets them first ("writer":true), stay as we are
    if (s.writer === false && connected && !canWrite) {
      if (!reconnectTimer) {
        reconnectTimer = setTimeout(function () {
          reconnectTimer = null;
          reconnecting = true;
          if (ws) { ws.close(); }
        }, 200 + Math.floor(Math.random() * 1800));
      }
    } else if (reconnectTimer) {
      clearTimeout(reconnectTimer);
      reconnectTimer = null;
    }
  }

  function sendCommand(cmd) {
    if (!ws || ws.readyState !== WebSocket.OPEN || !canWrite) { return; }
    cmd.token = token;
    ws.send(JSON.stringify(cmd));
    localBusy = true;
    setStatus('SBD started');
    updateControls();
  }

  function connect() {
    ws = new WebSocket('ws://' + location.host + '/ws');
    ws.onopen = function () { connected = true; retryDelay = 2000; updateControls(); };
    ws.onmessage = function (ev) {
      var m;
      try { m = JSON.parse(ev.data); } catch (e) { return; }
      if (m.t === 'hello') {
        canWrite = !!m.write;
        token = m.token || '';
        if (m.ssid) { document.title = m.ssid; $('title').textContent = m.ssid; }
        updateControls();
      } else if (m.t === 'state') {
        showState(m);
      } else if (m.t === 'reject') {
        localBusy = false;
        $('moWarning').textContent = m.msg || 'Rejected';
        updateControls();
      } else if (m.t === 'full') {
        $('note').textContent = 'Too many pages are connected. Close a page, and this page will try again.';
        retryDelay = 10000;
      }
    };
    ws.onclose = function () {
      connected = false;
      canWrite = false; // A new connection gets a new role
      token = '';
      localBusy = false;
      if (reconnectTimer) { clearTimeout(reconnectTimer); reconnectTimer = null; }
      updateControls();
      if (reconnecting) {
        reconnecting = false;
        connect(); // To get the free 'write' privileges
      } else {
        setTimeout(connect, retryDelay);
      }
    };
  }

  document.addEventListener('DOMContentLoaded', function () {
    $('moText').addEventListener('input', function () { $('moWarning').textContent = ''; filterMessage(); });
    sizeBoxes();
    window.addEventListener('resize', sizeBoxes);

    $('pasteLocation').addEventListener('click', function () {
      if (!rmc.lat || !rmc.lon) { return; }
      var text = rmc.lat + rmc.ns + ',' + rmc.lon + rmc.ew; // DD.DDDDDDDN,DDD.DDDDDDDE
      var box = $('moText');
      var start = box.selectionStart, end = box.selectionEnd;
      if (box.value.length - (end - start) + text.length > MO_MAX) {
        $('moWarning').textContent = 'There is not enough room in the message for the location.';
        return;
      }
      box.setRangeText(text, start, end, 'end'); // Insert at the cursor, replacing any selected text
      box.focus();
      $('moWarning').textContent = '';
      filterMessage();
    });

    $('send').addEventListener('click', function () {
      filterMessage();
      if (moTooLong) { return; }
      sendCommand({ t: 'send', msg: $('moText').value });
    });

    $('check').addEventListener('click', function () { sendCommand({ t: 'check' }); });

    updateControls();
    connect();
  });
})();
