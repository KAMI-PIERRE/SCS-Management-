// ─────────────────────────────────────────────────────────────────────────────
// SAN Tech Smart Classroom — Frontend JS
// ─────────────────────────────────────────────────────────────────────────────
const $ = id => document.getElementById(id);
let adminAuthenticated = true;
let autoDemoRunning    = false;

// ── API wrapper ───────────────────────────────────────────────────────────────
const api = async (url, options = {}) => {
  const { headers = {}, ...rest } = options;
  const response = await fetch('/api' + url, {
    headers: { 'Content-Type': 'application/json', ...headers },
    ...rest
  });
  const data = await response.json();
  if (!response.ok) throw new Error(data.error || 'Request failed');
  return data;
};

// ── Admin / boot ──────────────────────────────────────────────────────────────
function updateAdminView() {
  if ($('adminLoginPanel')) $('adminLoginPanel').hidden = true;
  if ($('adminControls'))   $('adminControls').hidden   = false;
}

async function checkAdminSession() {
  try {
    await api('/admin/session');
    adminAuthenticated = true;
    updateAdminView();
    await loadStudents();
  } catch (e) { toast(e.message); }
}

// ── Toast ─────────────────────────────────────────────────────────────────────
function toast(message, type) {
  const el = $('toast');
  if (!el) return;
  el.textContent  = message;
  el.style.display = 'block';
  el.style.background = type === 'denied' ? '#dc6262'
                       : type === 'ok'    ? '#1a9a78'
                       : '#13243a';
  clearTimeout(el._t);
  el._t = setTimeout(() => { el.style.display = 'none'; }, 2800);
}

// ── Clock ─────────────────────────────────────────────────────────────────────
function updateClock() {
  const now  = new Date();
  $('clock').textContent  = now.toLocaleTimeString([], { hour: '2-digit', minute: '2-digit' });
  $('date').textContent   = now.toLocaleDateString([], { weekday: 'long', month: 'short', day: 'numeric' });
  const h = now.getHours();
  $('period').textContent = h < 12 ? 'morning' : h < 18 ? 'afternoon' : 'evening';
}

// ── Dashboard refresh ─────────────────────────────────────────────────────────
async function refresh() {
  try {
    const [dashboard, evts] = await Promise.all([api('/dashboard'), api('/events')]);
    $('studentCount').textContent       = dashboard.occupancy;
    $('occupancyLarge').textContent     = dashboard.occupancy;
    $('doorStatus').textContent         = dashboard.door;
    $('lightStatus').textContent        = dashboard.lights;
    $('lightControlStatus').textContent = dashboard.lights.toUpperCase();
    $('doorBadge').textContent          = dashboard.door === 'Open' ? 'Access granted' : 'Secure';
    $('doorVisual').textContent         = dashboard.door;
    $('authorizedUsers').textContent    = dashboard.authorizedUsers;
    $('deniedAttempts').textContent     = dashboard.deniedAttempts;
    $('todayEntries').textContent       = dashboard.todayEntries;
    $('databaseStatus').textContent     = dashboard.database === 'connected' ? 'Connected' : 'Demo mode';
    $('lightIcon').className            = 'light-icon '   + dashboard.lights.toLowerCase();
    $('lightVisual').className          = 'light-symbol ' + dashboard.lights.toLowerCase();
    $('systemPill').textContent         = dashboard.database === 'connected' ? 'System ready' : 'Demo mode';

    // Keep auto-demo button in sync if something else toggled it
    if (dashboard.autoDemo !== undefined) {
      autoDemoRunning = dashboard.autoDemo;
      _updateAutoDemoUI();
    }

    renderEvents(evts);
  } catch (e) { toast(e.message); }
}

// ── Attendance ────────────────────────────────────────────────────────────────
async function loadAttendance() {
  try {
    const records = await api('/attendance');
    const date    = $('attendanceDate').value;
    const dateRecords = records.filter(r => localDateKey(r.time) === date);

    const unique = new Map();
    dateRecords.forEach(r => {
      const key = r.studentId || r.fingerprintId;
      if (!unique.has(key)) unique.set(key, r);
    });
    const attended = Array.from(unique.values());
    window.attendedStudentsForExport = attended;

    $('attendanceToday').textContent = attended.length;
    $('attendanceTotal').textContent = records.length;

    const q = ($('attendanceSearch')?.value || '').toLowerCase();
    const filtered = attended.filter(r =>
      `${r.name} ${r.studentId} ${r.fingerprintId || ''} ${r.rfidUid || ''}`.toLowerCase().includes(q)
    );

    $('attendanceTable').innerHTML = filtered.length
      ? filtered.map(r => `
        <tr>
          <td>${new Date(r.time).toLocaleString([], { dateStyle: 'medium', timeStyle: 'short' })}</td>
          <td><strong>${escapeHtml(r.name)}</strong></td>
          <td>${escapeHtml(r.studentId)}</td>
          <td>${r.fingerprintId
              ? `Fingerprint ${escapeHtml(r.fingerprintId)}`
              : `RFID ${escapeHtml(r.rfidUid || '')}`}</td>
          <td><span class="attendance-present">${escapeHtml(r.status)}</span></td>
        </tr>`).join('')
      : '<tr><td colspan="5" class="empty-state">No attendance records found.</td></tr>';
  } catch (e) { toast(e.message); }
}

function localDateKey(value) {
  const d = new Date(value);
  return `${d.getFullYear()}-${String(d.getMonth()+1).padStart(2,'0')}-${String(d.getDate()).padStart(2,'0')}`;
}

function csvCell(value) {
  let t = String(value ?? '');
  if (/^[\s]*[=+\-@]/.test(t)) t = `'${t}`;
  return `"${t.replace(/"/g,'""')}"`;
}

function exportAttendedStudents() {
  const list = window.attendedStudentsForExport || [];
  if (!list.length) { toast('No attended students to export for this date'); return; }
  const lines = [
    ['Attendance date', $('attendanceDate').value, ''],
    ['Student name', 'Student ID', 'Access credential', 'Attendance time'],
    ...list.map(s => [
      s.name, s.studentId,
      s.fingerprintId ? `Fingerprint ${s.fingerprintId}` : `RFID ${s.rfidUid || ''}`,
      new Date(s.time).toLocaleString()
    ])
  ];
  const csv  = lines.map(row => row.map(csvCell).join(',')).join('\r\n');
  const url  = URL.createObjectURL(new Blob([csv], { type: 'text/csv;charset=utf-8' }));
  const link = Object.assign(document.createElement('a'), {
    href: url, download: `classroom-attendance-${$('attendanceDate').value}.csv`
  });
  link.click();
  setTimeout(() => URL.revokeObjectURL(url), 1000);
}

// ── Students ──────────────────────────────────────────────────────────────────
async function loadStudents() {
  try {
    const list = await api('/students');
    $('studentTotal').textContent = list.length;
    const q = ($('studentSearch')?.value || '').toLowerCase();
    const filtered = list.filter(s =>
      `${s.name} ${s.studentId} ${s.fingerprintId||''} ${s.rfidUid||''}`.toLowerCase().includes(q)
    );
    $('studentList').innerHTML = filtered.length
      ? filtered.map(s => `
        <div class="student-row">
          <div class="student-avatar">${escapeHtml(s.name.charAt(0).toUpperCase())}</div>
          <div class="student-copy">
            <strong>${escapeHtml(s.name)}</strong>
            <small>${escapeHtml(s.studentId)} · ${s.fingerprintId
              ? `Fingerprint ${escapeHtml(s.fingerprintId)}`
              : `RFID ${escapeHtml(s.rfidUid||'')}`} · Registered ${s.registeredAt
              ? new Date(s.registeredAt).toLocaleDateString() : 'unknown'}</small>
          </div>
          ${adminAuthenticated
            ? `<button class="delete-student" data-student-id="${s.id}" title="Remove student">Remove</button>`
            : ''}
        </div>`).join('')
      : '<div class="empty-state">No registered students found.</div>';

    document.querySelectorAll('.delete-student').forEach(btn => {
      btn.onclick = async () => {
        const name = btn.closest('.student-row').querySelector('strong').textContent;
        if (!confirm(`Remove ${name}?`)) return;
        try {
          const r = await api(`/students/${btn.dataset.studentId}`, { method: 'DELETE' });
          toast(r.storage === 'database' ? 'Student deleted from database' : 'Student removed');
          loadStudents();
        } catch (e) { toast(e.message); }
      };
    });
  } catch (e) { toast(e.message); }
}

// ── Enrollment ────────────────────────────────────────────────────────────────
async function waitForEnrollment(jobId) {
  const deadline = Date.now() + 65_000;
  while (Date.now() < deadline) {
    const job = await api(`/enrollment/${encodeURIComponent(jobId)}`);
    if (job.status === 'complete') return job;
    if (job.status === 'failed' || job.status === 'expired')
      throw new Error(job.message || 'Enrollment failed');
    $('enrollmentStatus').textContent = job.message || 'Waiting for the sensor...';
    await new Promise(r => setTimeout(r, 1200));
  }
  throw new Error('Enrollment timed out. Check the ESP32 is online and try again.');
}

if ($('studentForm')) {
  const enroll = async method => {
    const buttons = [$('enrollButton'), $('enrollRfidButton')];
    const btn     = method === 'rfid' ? $('enrollRfidButton') : $('enrollButton');
    const status  = $('enrollmentStatus');
    buttons.forEach(b => { b.disabled = true; });
    btn.innerHTML = '<span class="enrollment-spinner" aria-hidden="true"></span> Waiting for sensor…';
    status.className   = 'result-box';
    status.textContent = method === 'rfid'
      ? 'Connecting to ESP32. Have the student\'s RFID card ready.'
      : 'Connecting to ESP32 fingerprint sensor.';
    try {
      const { jobId } = await api('/enrollment/start', {
        method: 'POST',
        body: JSON.stringify({ name: $('studentName').value.trim(), studentId: $('studentId').value.trim(), method })
      });
      const result = await waitForEnrollment(jobId);
      $('studentForm').reset();
      status.className   = 'result-box success';
      status.textContent = method === 'rfid'
        ? `${result.student.name} registered with RFID card ${result.student.rfidUid}.`
        : `${result.student.name} registered. Sensor assigned fingerprint ID ${result.student.fingerprintId}.`;
      toast('Student registration complete', 'ok');
      await Promise.all([loadStudents(), refresh()]);
    } catch (e) {
      status.className   = 'result-box denied';
      status.textContent = e.message;
    } finally {
      buttons.forEach(b => { b.disabled = false; });
      btn.innerHTML = method === 'rfid'
        ? '<svg aria-hidden="true" viewBox="0 0 24 24"><path d="M5 8a10 10 0 0 1 14 0M8 11a6 6 0 0 1 8 0m-5 3a2 2 0 0 1 2 0M12 16v5m5-7a5 5 0 0 1 1 3"/></svg> Register by tapping RFID card'
        : '<svg aria-hidden="true" viewBox="0 0 24 24"><path d="M12 3a8 8 0 0 0-8 8m16 0a8 8 0 0 0-8-8m-8 9a8 8 0 0 0 16 0M8 11a4 4 0 0 1 8 0m-8 3a4 4 0 0 0 8 0m-4-7v2m0 7v5m-4-5v3m8-3v3"/></svg> Register with fingerprint';
    }
  };
  $('studentForm').onsubmit = e => { e.preventDefault(); enroll('fingerprint'); };
  $('enrollRfidButton').onclick = () => { if ($('studentForm').reportValidity()) enroll('rfid'); };
  $('studentSearch').oninput = loadStudents;
}

if ($('attendanceSearch')) $('attendanceSearch').oninput = loadAttendance;
if ($('attendanceDate')) {
  $('attendanceDate').value    = localDateKey(new Date());
  $('attendanceDate').onchange = loadAttendance;
}
if ($('exportAttendance')) $('exportAttendance').onclick = exportAttendedStudents;

// ── Events renderer ───────────────────────────────────────────────────────────
function renderEvents(evts) {
  $('eventList').innerHTML = evts.slice(0, 8).map(ev => {
    const icon = ev.type === 'authorized' || ev.type === 'entry' ? '✓'
               : ev.type === 'denied' ? '×'
               : ev.type === 'exit'   ? '↗' : '•';
    return `<div class="event ${ev.type}">
      <span class="event-dot ${ev.type}">${icon}</span>
      <div class="event-copy">
        <strong>${escapeHtml(ev.title)}</strong>
        <small>${escapeHtml(ev.detail)} · ${new Date(ev.time).toLocaleTimeString([],{hour:'2-digit',minute:'2-digit'})}</small>
      </div></div>`;
  }).join('');
}

function escapeHtml(v) {
  return String(v).replace(/[&<>"']/g,
    c => ({'&':'&amp;','<':'&lt;','>':'&gt;','"':'&quot;',"'":'&#39;'}[c]));
}

// ── Control buttons ───────────────────────────────────────────────────────────
document.querySelectorAll('.nav').forEach(btn => btn.onclick = () => {
  document.querySelectorAll('.nav').forEach(b => b.classList.remove('active'));
  btn.classList.add('active');
  document.querySelectorAll('.page').forEach(p => p.classList.remove('show'));
  $(btn.dataset.page).classList.add('show');
  $('heading').textContent = btn.dataset.label;
  if (btn.dataset.page === 'students')   loadStudents();
  if (btn.dataset.page === 'attendance') loadAttendance();
});

$('refreshBtn').onclick  = refresh;
$('openDoor').onclick    = () => control('/door/open',    'Door opened');
$('closeDoor').onclick   = () => control('/door/close',   'Door locked');
$('lightOn').onclick     = () => control('/lights/on',    'Light switched on');
$('lightOff').onclick    = () => control('/lights/off',   'Light switched off');
$('entryBtn').onclick    = () => control('/occupancy/entry', 'Entry detected');
$('exitBtn').onclick     = () => control('/occupancy/exit',  'Exit detected');
$('clearEvents').onclick = () => {
  $('eventList').innerHTML = '<div class="event"><span class="event-dot">•</span>'
    + '<div class="event-copy"><strong>Activity cleared</strong>'
    + '<small>Waiting for new events</small></div></div>';
};

async function control(url, message) {
  try { await api(url, { method: 'POST', body: '{}' }); toast(message, 'ok'); refresh(); }
  catch (e) { toast(e.message); }
}

$('accessForm').onsubmit = async e => {
  e.preventDefault();
  const authorized = $('accessResult').value === 'authorized';
  try {
    const result = await api('/access', {
      method: 'POST',
      body: JSON.stringify({ authorized, fingerprintId: $('fingerprintId').value.trim() })
    });
    const box = $('accessResultBox');
    box.className   = 'result-box ' + (result.student ? 'success' : 'denied');
    box.textContent = result.student
      ? `Fingerprint authorized — ${result.student.name} — door opened.`
      : 'Fingerprint denied — student is not registered — door remains locked.';
    refresh();
  } catch (e) { toast(e.message); }
};

// ═════════════════════════════════════════════════════════════════════════════
// SIMULATION / DEMO CONTROLS
// ═════════════════════════════════════════════════════════════════════════════

const SIM_LABELS = {
  entry:       { title: 'IR Entry sensor triggered',       color: 'ok'     },
  exit:        { title: 'IR Exit sensor triggered',        color: 'ok'     },
  rfid:        { title: 'RFID card tap — access granted',  color: 'ok'     },
  fingerprint: { title: 'Fingerprint matched — door open', color: 'ok'     },
  denied:      { title: 'Unknown card — access denied',    color: 'denied' },
  reset:       { title: 'State reset to zero',             color: 'ok'     },
};

async function sim(type) {
  const box = $('simResult');
  if (box) { box.className = 'result-box'; box.textContent = 'Sending…'; }

  try {
    const data = await fetch(`/api/simulate/${type}`, {
      method: 'POST', headers: { 'Content-Type': 'application/json' }, body: '{}'
    }).then(r => r.json());

    const label = SIM_LABELS[type] || { title: type, color: 'ok' };

    // Build a readable result message
    let detail = label.title;
    if (data.student)       detail += ` — ${data.student.name}`;
    if (data.state)         detail += ` | Occupancy: ${data.state.occupancy}`;
    if (data.event?.detail) detail += ` | ${data.event.detail}`;

    if (box) {
      box.className   = `result-box ${label.color === 'denied' ? 'denied' : 'success'}`;
      box.textContent = detail;
    }
    toast(label.title, label.color);
    await refresh();
    if ($('attendanceDate') && new Date($('attendanceDate').value).toDateString() === new Date().toDateString()) {
      await loadAttendance();
    }
  } catch (e) {
    if (box) { box.className = 'result-box denied'; box.textContent = 'Error: ' + e.message; }
    toast(e.message);
  }
}

// Auto-demo toggle
async function simAuto() {
  try {
    const data = await fetch('/api/simulate/auto', {
      method: 'POST', headers: { 'Content-Type': 'application/json' }, body: '{}'
    }).then(r => r.json());
    autoDemoRunning = data.autoDemo;
    _updateAutoDemoUI();
    toast(autoDemoRunning ? 'Auto-Demo started — events every 25 s' : 'Auto-Demo stopped', autoDemoRunning ? 'ok' : '');
  } catch (e) { toast(e.message); }
}

function _updateAutoDemoUI() {
  const btn    = $('autoDemoBtn');
  const banner = $('autoDemoBanner');
  if (btn) {
    btn.textContent = autoDemoRunning ? '⏹  Stop Auto-Demo' : '▶  Start Auto-Demo';
    btn.className   = autoDemoRunning ? 'secondary' : 'primary';
    btn.style.width   = '100%';
    btn.style.padding = '14px';
    btn.style.fontSize = '1em';
  }
  if (banner) banner.style.display = autoDemoRunning ? 'flex' : 'none';
}

// Expose to inline onclick handlers in index.html
window.sim     = sim;
window.simAuto = simAuto;

// ── Boot ──────────────────────────────────────────────────────────────────────
updateClock();
updateAdminView();
checkAdminSession();
setInterval(updateClock, 1000);
refresh();
loadStudents();
loadAttendance();
setInterval(refresh, 5000);
