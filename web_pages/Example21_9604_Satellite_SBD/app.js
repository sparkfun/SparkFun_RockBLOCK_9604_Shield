// SparkFun RockBLOCK 9604 Shield - Example21_9604_Satellite_SBD - web page script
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
  var MO_MAX = 340;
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

  function setBadge(text, cls) {
    var b = $('role');
    b.textContent = text;
    b.className = 'badge ' + cls;
  }

  function updateControls() {
    var write = connected && canWrite;
    var busy = serverBusy || localBusy;
    $('send').disabled = !write || busy;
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
    if (box.value.length > MO_MAX) {
      box.value = box.value.substring(0, MO_MAX);
      warning = 'The message has been shortened to ' + MO_MAX + ' characters.';
    }
    if (warning) { $('moWarning').textContent = warning; }
    $('moCount').textContent = box.value.length + ' / ' + MO_MAX;
  }

  function showState(s) {
    $('timeDate').textContent = 'Time: ' + (s.time || '--:--:--') + '  Date: ' + (s.date || '----/--/--');
    rmc.lat = s.lat ? s.lat : ''; rmc.ns = s.ns || '';
    rmc.lon = s.lon ? s.lon : ''; rmc.ew = s.ew || '';
    $('lat').textContent = 'Lat: ' + (rmc.lat ? rmc.lat + ' ' + rmc.ns : 'Not Available');
    $('lon').textContent = 'Lon: ' + (rmc.lon ? rmc.lon + ' ' + rmc.ew : 'Not Available');
    serverBusy = !!s.busy;
    localBusy = false;
    $('status').value = s.status || '';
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
    $('status').value = 'SBD started';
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
      sendCommand({ t: 'send', msg: $('moText').value });
    });

    $('check').addEventListener('click', function () { sendCommand({ t: 'check' }); });

    updateControls();
    connect();
  });
})();
