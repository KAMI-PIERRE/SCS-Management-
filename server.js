require("dotenv").config();
const express = require("express");
const cors    = require("cors");
const path    = require("path");
const { randomUUID } = require("crypto");

// ── Supabase JS client (optional) ────────────────────────────────────────────
// If SUPABASE_URL + SUPABASE_ANON_KEY are set the system persists to Supabase.
// Otherwise everything runs in-memory (demo / simulation mode).
let supabase         = null;
let databaseAvailable = false;

if (process.env.SUPABASE_URL && process.env.SUPABASE_ANON_KEY) {
  try {
    const { createClient } = require("@supabase/supabase-js");
    supabase = createClient(
      process.env.SUPABASE_URL,
      process.env.SUPABASE_ANON_KEY
    );
    console.log("Supabase client initialised.");
  } catch (e) {
    console.warn("Could not create Supabase client:", e.message);
  }
}

// ── Express setup ─────────────────────────────────────────────────────────────
const app = express();
app.use(cors());
app.use(express.json());
app.use(express.urlencoded({ extended: true }));
app.use(express.static(path.join(__dirname, "public")));
app.get("/app.js",    (req, res, next) => res.sendFile(path.join(__dirname, "app.js"),    e => e && next(e)));
app.get("/style.css", (req, res, next) => res.sendFile(path.join(__dirname, "style.css"), e => e && next(e)));

// ═════════════════════════════════════════════════════════════════════════════
// DEMO / SIMULATION DATA
// ═════════════════════════════════════════════════════════════════════════════

const DEMO_STUDENTS = [
  { id:1,  name:"Alice Uwimana",      studentId:"STU-001", fingerprintId:"1",  rfidUid:"A1B2C3D4", registeredAt:"2026-09-01T08:00:00Z" },
  { id:2,  name:"Brian Nkurunziza",   studentId:"STU-002", fingerprintId:"2",  rfidUid:"B2C3D4E5", registeredAt:"2026-09-01T08:05:00Z" },
  { id:3,  name:"Claire Mukamana",    studentId:"STU-003", fingerprintId:"3",  rfidUid:"C3D4E5F6", registeredAt:"2026-09-01T08:10:00Z" },
  { id:4,  name:"David Habimana",     studentId:"STU-004", fingerprintId:"4",  rfidUid:"D4E5F6A7", registeredAt:"2026-09-01T08:15:00Z" },
  { id:5,  name:"Esther Kalinda",     studentId:"STU-005", fingerprintId:"5",  rfidUid:"E5F6A7B8", registeredAt:"2026-09-01T08:20:00Z" },
  { id:6,  name:"Frank Bizimana",     studentId:"STU-006", fingerprintId:"6",  rfidUid:"F6A7B8C9", registeredAt:"2026-09-02T08:00:00Z" },
  { id:7,  name:"Grace Nyiraneza",    studentId:"STU-007", fingerprintId:"7",  rfidUid:"A7B8C9DA", registeredAt:"2026-09-02T08:05:00Z" },
  { id:8,  name:"Henri Mugisha",      studentId:"STU-008", fingerprintId:"8",  rfidUid:"B8C9DAEB", registeredAt:"2026-09-02T08:10:00Z" },
  { id:9,  name:"Iris Uwase",         studentId:"STU-009", fingerprintId:"9",  rfidUid:"C9DAEBFC", registeredAt:"2026-09-02T08:15:00Z" },
  { id:10, name:"Jean-Paul Nshimiye", studentId:"STU-010", fingerprintId:"10", rfidUid:"DAEBFC0D", registeredAt:"2026-09-02T08:20:00Z" },
  { id:11, name:"Karen Mutesi",       studentId:"STU-011", fingerprintId:"11", rfidUid:"EBFC0D1E", registeredAt:"2026-09-03T08:00:00Z" },
  { id:12, name:"Leon Ndayisaba",     studentId:"STU-012", fingerprintId:"12", rfidUid:"FC0D1E2F", registeredAt:"2026-09-03T08:05:00Z" },
];

function buildDemoAttendance() {
  const records = [];
  let id = 1;
  for (let d = 6; d >= 0; d--) {
    const date = new Date();
    date.setDate(date.getDate() - d);
    const dateStr = date.toISOString().slice(0, 10);
    const count   = 8 + Math.floor(Math.random() * 3);
    const shuffled = [...DEMO_STUDENTS].sort(() => Math.random() - 0.5).slice(0, count);
    shuffled.forEach(s => {
      const mins = 45 + Math.floor(Math.random() * 45);
      const hrs  = 7  + Math.floor(mins / 60);
      const m    = mins % 60;
      const time = `${dateStr}T${String(hrs).padStart(2,"0")}:${String(m).padStart(2,"0")}:00Z`;
      const useRfid = Math.random() > 0.5;
      records.push({ id, studentId:s.studentId, name:s.name,
        fingerprintId: useRfid ? null : s.fingerprintId,
        rfidUid:       useRfid ? s.rfidUid : null,
        time, status:"Present" });
      id++;
    });
  }
  return records.sort((a,b) => new Date(b.time) - new Date(a.time));
}

// ── In-memory state ───────────────────────────────────────────────────────────
let state = { occupancy:3, door:"Locked", lights:"On", lastUpdate:new Date() };
let students   = [...DEMO_STUDENTS];
let attendance = buildDemoAttendance();
let events = [
  { type:"authorized", title:"Authorized entry",  detail:"Alice Uwimana · RFID A1B2C3D4",       time:new Date(Date.now()-120000).toISOString() },
  { type:"entry",      title:"Student entered",   detail:"Occupancy: 3",                         time:new Date(Date.now()-90000).toISOString()  },
  { type:"authorized", title:"Authorized entry",  detail:"Brian Nkurunziza · Fingerprint #2",    time:new Date(Date.now()-60000).toISOString()  },
  { type:"denied",     title:"RFID denied",       detail:"RFID card DEADBEEF is not registered", time:new Date(Date.now()-30000).toISOString()  },
  { type:"system",     title:"System ready",      detail:"Smart classroom monitoring started",   time:new Date(Date.now()-300000).toISOString() },
];

const enrollmentJobs     = new Map();
const ENROLLMENT_TIMEOUT = 60_000;

// ── Auto-demo ticker ──────────────────────────────────────────────────────────
let autoDemoActive = false;
let autoDemoTimer  = null;
function startAutoDemo() { if (autoDemoTimer) return; autoDemoTimer = setInterval(autoDemoTick, 25_000); autoDemoActive = true; }
function stopAutoDemo()  { if (autoDemoTimer) { clearInterval(autoDemoTimer); autoDemoTimer = null; } autoDemoActive = false; }
function autoDemoTick()  { const r = Math.random(); r<.25?simulateEntry():r<.5?simulateExit():r<.75?simulateRfid():simulateFingerprint(); }

// ── Simulation helpers ────────────────────────────────────────────────────────
function pushEvent(ev) { events.unshift(ev); if (events.length > 100) events.pop(); }
function randomStudent() { return students[Math.floor(Math.random()*students.length)]; }

function simulateEntry() {
  state.occupancy++; state.lights="On"; state.lastUpdate=new Date();
  pushEvent({ type:"entry", title:"Student entered", detail:`Occupancy: ${state.occupancy}`, time:new Date().toISOString() });
}
function simulateExit() {
  state.occupancy=Math.max(0,state.occupancy-1); state.lights=state.occupancy>0?"On":"Off"; state.lastUpdate=new Date();
  pushEvent({ type:"exit", title:"Student exited", detail:`Occupancy: ${state.occupancy}`, time:new Date().toISOString() });
}
function simulateRfid(s) {
  s = s || randomStudent(); state.door="Open"; state.lastUpdate=new Date();
  const rec = { id:attendance.length+1, studentId:s.studentId, name:s.name, fingerprintId:null, rfidUid:s.rfidUid, time:new Date().toISOString(), status:"Present" };
  attendance.unshift(rec);
  pushEvent({ type:"authorized", title:"Authorized entry", detail:`${s.name} · RFID ${s.rfidUid}`, time:new Date().toISOString() });
  dbInsertAttendance(rec);
  setTimeout(()=>{ state.door="Locked"; }, 4000);
  return s;
}
function simulateFingerprint(s) {
  s = s || randomStudent(); state.door="Open"; state.lastUpdate=new Date();
  const rec = { id:attendance.length+1, studentId:s.studentId, name:s.name, fingerprintId:s.fingerprintId, rfidUid:null, time:new Date().toISOString(), status:"Present" };
  attendance.unshift(rec);
  pushEvent({ type:"authorized", title:"Authorized entry", detail:`${s.name} · Fingerprint #${s.fingerprintId}`, time:new Date().toISOString() });
  dbInsertAttendance(rec);
  setTimeout(()=>{ state.door="Locked"; }, 4000);
  return s;
}
function simulateDenied() {
  const uid = ["DEADBEEF","CAFEBABE","12345678","FFFFFFFF"][Math.floor(Math.random()*4)];
  pushEvent({ type:"denied", title:"RFID denied", detail:`RFID card ${uid} is not registered`, time:new Date().toISOString() });
}

// ── Supabase DB helpers ───────────────────────────────────────────────────────
async function dbInsertAttendance(rec) {
  if (!supabase) return;
  const { error } = await supabase.from("attendance_records").insert({
    student_code:   rec.studentId,
    student_name:   rec.name,
    fingerprint_id: rec.fingerprintId || null,
    rfid_uid:       rec.rfidUid       || null,
    entry_time:     rec.time,
  });
  if (error) console.error("attendance insert:", error.message);
}

async function dbInsertStudent(s) {
  if (!supabase) return null;
  const { data, error } = await supabase.from("students").insert({
    student_name:   s.name,
    student_code:   s.studentId,
    fingerprint_id: s.fingerprintId || null,
    rfid_uid:       s.rfidUid       || null,
  }).select("id").single();
  if (error) { console.error("student insert:", error.message); return null; }
  return data.id;
}

async function dbDeleteStudent(id) {
  if (!supabase) return true;
  const { error } = await supabase.from("students").delete().eq("id", id);
  if (error) { console.error("student delete:", error.message); return false; }
  return true;
}

// ── Database bootstrap ────────────────────────────────────────────────────────
async function prepareDatabase() {
  if (!supabase) {
    console.log("No Supabase credentials — running in demo / simulation mode.");
    return;
  }
  try {
    // Load real students
    const { data: sRows, error: sErr } = await supabase
      .from("students")
      .select("id, student_name, student_code, fingerprint_id, rfid_uid, registered_at")
      .order("id", { ascending: false });

    if (sErr) throw sErr;

    if (sRows && sRows.length > 0) {
      // Real data exists — use it on top of demo data
      students = sRows.map(r => ({
        id:            r.id,
        name:          r.student_name,
        studentId:     r.student_code,
        fingerprintId: r.fingerprint_id,
        rfidUid:       r.rfid_uid,
        registeredAt:  r.registered_at,
      }));
      console.log(`Loaded ${students.length} students from Supabase.`);
    } else {
      // No real data yet — seed demo students into Supabase
      console.log("No students in Supabase yet — seeding demo students...");
      for (const s of DEMO_STUDENTS) {
        const { error } = await supabase.from("students").upsert({
          id:             s.id,
          student_name:   s.name,
          student_code:   s.studentId,
          fingerprint_id: s.fingerprintId,
          rfid_uid:       s.rfidUid,
          registered_at:  s.registeredAt,
        }, { onConflict: "id" });
        if (error) console.error("seed student:", error.message);
      }
      console.log("Demo students seeded.");
    }

    // Load real attendance
    const { data: aRows, error: aErr } = await supabase
      .from("attendance_records")
      .select("id, student_code, student_name, fingerprint_id, rfid_uid, entry_time")
      .order("entry_time", { ascending: false })
      .limit(300);

    if (aErr) throw aErr;

    if (aRows && aRows.length > 0) {
      attendance = aRows.map(r => ({
        id:            r.id,
        studentId:     r.student_code,
        name:          r.student_name,
        fingerprintId: r.fingerprint_id,
        rfidUid:       r.rfid_uid,
        time:          r.entry_time,
        status:        "Present",
      }));
      console.log(`Loaded ${attendance.length} attendance records from Supabase.`);
    } else {
      // Seed demo attendance
      console.log("No attendance in Supabase yet — seeding demo attendance...");
      const demoAtt = buildDemoAttendance();
      for (const r of demoAtt) {
        const { error } = await supabase.from("attendance_records").insert({
          student_code:   r.studentId,
          student_name:   r.name,
          fingerprint_id: r.fingerprintId || null,
          rfid_uid:       r.rfidUid       || null,
          entry_time:     r.time,
        });
        if (error) console.error("seed attendance:", error.message);
      }
      attendance = demoAtt;
      console.log("Demo attendance seeded.");
    }

    databaseAvailable = true;
    console.log("Supabase ready.");
  } catch (err) {
    databaseAvailable = false;
    console.error("Supabase init failed — demo mode:", err.message);
  }
}
prepareDatabase();

// ── Utilities ─────────────────────────────────────────────────────────────────
function expireStaleEnrollmentJobs(now = Date.now()) {
  for (const job of enrollmentJobs.values()) {
    if (!["queued","capturing"].includes(job.status)) continue;
    if (now - job.createdAt <= ENROLLMENT_TIMEOUT) continue;
    job.status  = "expired";
    job.message = "Enrollment timed out.";
  }
}
function nextStudentCode() {
  const ex = new Set(students.map(s => s.studentId));
  let n = 1;
  while (ex.has(`STU-${String(n).padStart(3,"0")}`)) n++;
  return `STU-${String(n).padStart(3,"0")}`;
}

// ═════════════════════════════════════════════════════════════════════════════
// API ROUTES — identical surface to original; now backed by Supabase
// ═════════════════════════════════════════════════════════════════════════════

app.get("/api/health", async (req, res) => {
  if (!supabase) return res.json({ status:"ok", database:"demo" });
  const { error } = await supabase.from("students").select("id").limit(1);
  if (error) { databaseAvailable=false; return res.status(503).json({ status:"error", database:"disconnected", error:error.message }); }
  databaseAvailable = true;
  res.json({ status:"ok", database:"connected" });
});

app.post("/api/admin/session",   (req, res) => res.json({ authenticated:true }));
app.get("/api/admin/session",    (req, res) => res.json({ authenticated:true }));
app.delete("/api/admin/session", (req, res) => res.json({ status:"ok" }));

app.get("/api/dashboard", (req, res) => {
  const today = new Date().toISOString().slice(0,10);
  const todayEntries = new Set(
    attendance.filter(r => new Date(r.time).toISOString().slice(0,10)===today).map(r=>r.studentId||r.fingerprintId)
  ).size;
  res.json({ ...state, database:databaseAvailable?"connected":"demo",
    authorizedUsers:students.length, deniedAttempts:events.filter(e=>e.type==="denied").length,
    todayEntries, autoDemo:autoDemoActive });
});

app.get("/api/state", (req, res) => res.json(state));

app.post("/api/device/state", (req, res) => {
  state = { occupancy:Math.max(0,Number(req.body.occupancy??state.occupancy)),
    door:(req.body.door==="OPEN"||req.body.door==="Open")?"Open":"Locked",
    lights:(req.body.occupancy>0||req.body.lamp==="ON")?"On":"Off", lastUpdate:new Date() };
  res.json({ status:"ok", state });
});

app.post("/api/access", async (req, res) => {
  const fpId    = String(req.body.fingerprintId||"").trim();
  const rfidUid = String(req.body.rfidUid||"").trim().toUpperCase();
  const student = rfidUid
    ? students.find(s=>String(s.rfidUid||"").toUpperCase()===rfidUid)
    : students.find(s=>s.fingerprintId===fpId);
  const authorized = Boolean(student)&&(Boolean(rfidUid)||req.body.authorized===true);
  const ev = {
    type:   authorized?"authorized":"denied",
    title:  authorized?"Authorized entry":`${rfidUid?"RFID":"Fingerprint"} denied`,
    detail: authorized
      ? `${student.name} · ${rfidUid?`RFID ${rfidUid}`:`Fingerprint ID ${fpId}`}`
      : (rfidUid?`RFID card ${rfidUid} is not registered`:fpId?`Fingerprint #${fpId} is not registered`:"Unknown credential"),
    time: new Date().toISOString(),
  };
  pushEvent(ev);
  if (authorized) {
    state.door="Open";
    const rec = { id:attendance.length+1, studentId:student.studentId, name:student.name,
      fingerprintId:student.fingerprintId||null, rfidUid:student.rfidUid||null,
      time:new Date().toISOString(), status:"Present" };
    attendance.unshift(rec);
    await dbInsertAttendance(rec);
  }
  res.json({ status:"ok", authorized, event:ev, door:state.door, student:student||null });
});

app.get("/api/attendance", (req, res) => res.json(attendance));
app.get("/api/students",   (req, res) => res.json(students));

app.post("/api/students", async (req, res) => {
  const name = String(req.body.name||"").trim();
  const fpId = String(req.body.fingerprintId||"").trim();
  const stuId= String(req.body.studentId||"").trim();
  if (!name||!fpId) return res.status(400).json({ error:"Name and fingerprint ID are required" });
  if (students.some(s=>s.fingerprintId===fpId)) return res.status(409).json({ error:"Fingerprint ID already registered" });
  const student = { id:students.length?Math.max(...students.map(s=>s.id))+1:1, name, fingerprintId:fpId, studentId:stuId||nextStudentCode(), registeredAt:new Date().toISOString() };
  students.unshift(student);
  const dbId = await dbInsertStudent(student);
  if (dbId) student.id = dbId;
  res.status(201).json(student);
});

app.delete("/api/students/:id", async (req, res) => {
  const id = Number(req.params.id);
  if (!students.some(s=>s.id===id)) return res.status(404).json({ error:"Student not found" });
  if (databaseAvailable) {
    const ok = await dbDeleteStudent(id);
    if (!ok) return res.status(503).json({ error:"Database delete failed" });
  }
  students = students.filter(s=>s.id!==id);
  res.json({ status:"ok", storage:databaseAvailable?"database":"demo" });
});

app.post("/api/occupancy/:action", (req, res) => {
  const { action } = req.params;
  if (!["entry","exit"].includes(action)) return res.status(400).json({ error:"Bad action" });
  state.occupancy = action==="entry"?state.occupancy+1:Math.max(0,state.occupancy-1);
  state.lights    = state.occupancy>0?"On":"Off"; state.lastUpdate=new Date();
  pushEvent({ type:action, title:action==="entry"?"Student entered":"Student exited", detail:`Occupancy: ${state.occupancy}`, time:state.lastUpdate.toISOString() });
  res.json({ status:"ok", state });
});

app.post("/api/door/:action", (req, res) => {
  if (!["open","close"].includes(req.params.action)) return res.status(400).json({ error:"Bad action" });
  state.door=req.params.action==="open"?"Open":"Locked"; state.lastUpdate=new Date();
  res.json({ status:"ok", state });
});

app.post("/api/lights/:action", (req, res) => {
  if (!["on","off"].includes(req.params.action)) return res.status(400).json({ error:"Bad action" });
  state.lights=req.params.action==="on"?"On":"Off"; state.lastUpdate=new Date();
  res.json({ status:"ok", state });
});

app.get("/api/events", (req, res) => res.json(events));

// ── Simulation endpoints ──────────────────────────────────────────────────────
app.post("/api/simulate/entry",       (req, res) => { simulateEntry();      res.json({ status:"ok", state, event:events[0] }); });
app.post("/api/simulate/exit",        (req, res) => { simulateExit();       res.json({ status:"ok", state, event:events[0] }); });
app.post("/api/simulate/rfid",        (req, res) => { const s=simulateRfid();         res.json({ status:"ok", authorized:true, student:s, state, event:events[0] }); });
app.post("/api/simulate/fingerprint", (req, res) => { const s=simulateFingerprint();  res.json({ status:"ok", authorized:true, student:s, state, event:events[0] }); });
app.post("/api/simulate/denied",      (req, res) => { simulateDenied();     res.json({ status:"ok", event:events[0] }); });
app.post("/api/simulate/auto",        (req, res) => { autoDemoActive?stopAutoDemo():startAutoDemo(); res.json({ status:"ok", autoDemo:autoDemoActive }); });
app.post("/api/simulate/reset",       (req, res) => {
  state={ occupancy:0, door:"Locked", lights:"Off", lastUpdate:new Date() };
  pushEvent({ type:"system", title:"Demo reset", detail:"State reset to zero", time:new Date().toISOString() });
  res.json({ status:"ok", state });
});

// ── Enrollment job system ─────────────────────────────────────────────────────
app.post("/api/enrollment/start", (req, res) => {
  const name=String(req.body.name||"").trim(), stuId=String(req.body.studentId||"").trim(), method=String(req.body.method||"");
  if (!name) return res.status(400).json({ error:"Student name is required" });
  if (!["fingerprint","rfid"].includes(method)) return res.status(400).json({ error:"Choose fingerprint or rfid" });
  if (stuId&&students.some(s=>s.studentId===stuId)) return res.status(409).json({ error:"Student ID already registered" });
  expireStaleEnrollmentJobs();
  const busy=Array.from(enrollmentJobs.values()).find(j=>["queued","capturing"].includes(j.status));
  if (busy) return res.status(409).json({ error:"Another enrollment is already in progress" });
  const job={ id:randomUUID(), name, studentId:stuId||nextStudentCode(), method, status:"queued",
    message:`Waiting for ESP32 ${method} sensor...`, createdAt:Date.now() };
  enrollmentJobs.set(job.id,job);
  res.status(202).json({ jobId:job.id, status:job.status });
});

app.get("/api/enrollment/:jobId", (req, res) => {
  const job=enrollmentJobs.get(req.params.jobId);
  if (!job) return res.status(404).json({ error:"Enrollment not found" });
  expireStaleEnrollmentJobs(); res.json(job);
});

app.get("/api/device/enrollment/next", (req, res) => {
  expireStaleEnrollmentJobs();
  const job=Array.from(enrollmentJobs.values()).find(j=>j.status==="queued");
  if (!job) return res.json({ job:null });
  job.status="capturing"; job.message="ESP32 connected. Preparing sensor...";
  res.json({ job:{ id:job.id, name:job.name, method:job.method } });
});

app.post("/api/device/enrollment/:jobId/status", (req, res) => {
  const job=enrollmentJobs.get(req.params.jobId);
  if (!job||job.status!=="capturing") return res.status(404).json({ error:"Job not active" });
  job.message=String(req.body.message||"").slice(0,180); res.json({ status:"ok" });
});

app.post("/api/device/enrollment/:jobId/complete", async (req, res) => {
  const job=enrollmentJobs.get(req.params.jobId);
  if (!job||job.status!=="capturing") return res.status(404).json({ error:"Job not active" });
  if (req.body.success===false) { job.status="failed"; job.message=String(req.body.message||"Enrollment failed").slice(0,180); return res.json({ status:"failed", message:job.message }); }
  const fpId   = job.method==="fingerprint"?Number(req.body.fingerprintId):null;
  const rfidUid= job.method==="rfid"?String(req.body.rfidUid||"").trim().toUpperCase():null;
  if (job.method==="fingerprint"&&(!Number.isInteger(fpId)||fpId<1||fpId>127)) { job.status="failed"; job.message="Invalid fingerprint ID."; return res.status(400).json({ error:job.message }); }
  if (job.method==="rfid"&&!/^(?:[0-9A-F]{8}|[0-9A-F]{14}|[0-9A-F]{20})$/.test(rfidUid||"")) { job.status="failed"; job.message="Invalid RFID UID."; return res.status(400).json({ error:job.message }); }
  const student={ id:students.length?Math.max(...students.map(s=>s.id))+1:1, name:job.name,
    fingerprintId:fpId===null?null:String(fpId), rfidUid, studentId:job.studentId, registeredAt:new Date().toISOString() };
  students.unshift(student);
  const dbId = await dbInsertStudent(student);
  if (dbId) student.id=dbId;
  job.status="complete"; job.fingerprintId=student.fingerprintId; job.rfidUid=student.rfidUid;
  job.student=student; job.message=`${student.name} registered successfully.`;
  res.json({ status:"ok", student });
});

// ── ESP32 firmware legacy routes ──────────────────────────────────────────────
app.get("/sync",    (req, res) => { const e=parseInt(req.query.epoch||"0",10); e>1700000000?res.send("Synced"):res.status(400).send("Invalid epoch"); });
app.get("/control", (req, res) => {
  if (req.query.act==="door_open")     { state.door="Open"; setTimeout(()=>{state.door="Locked";},4000); }
  else if (req.query.act==="lamp_toggle") state.lights=state.lights==="On"?"Off":"On";
  else if (req.query.act==="reset_count"){ state.occupancy=0; state.lights="Off"; }
  res.send("OK");
});

// ── SPA catch-all ─────────────────────────────────────────────────────────────
app.get("*", (req, res, next) => {
  if (req.path.startsWith("/api/")) return next();
  res.sendFile(path.join(__dirname,"public","index.html"), err => {
    if (!err) return;
    if (err.code!=="ENOENT") return next(err);
    res.sendFile(path.join(__dirname,"index.html"), next);
  });
});

const PORT = process.env.PORT || 3000;
app.listen(PORT, () => console.log(`SAN Tech Smart Classroom running at http://localhost:${PORT}`));
