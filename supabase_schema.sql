CREATE TABLE IF NOT EXISTS students (
  id             SERIAL       PRIMARY KEY,
  student_name   VARCHAR(150) NOT NULL,
  student_code   VARCHAR(80),
  fingerprint_id VARCHAR(80)  UNIQUE,
  rfid_uid       VARCHAR(40)  UNIQUE,
  registered_at  TIMESTAMPTZ  NOT NULL DEFAULT NOW()
);

CREATE INDEX IF NOT EXISTS idx_students_fp   ON students(fingerprint_id);
CREATE INDEX IF NOT EXISTS idx_students_rfid ON students(rfid_uid);

CREATE TABLE IF NOT EXISTS attendance_records (
  id             BIGSERIAL    PRIMARY KEY,
  student_code   VARCHAR(80),
  student_name   VARCHAR(150) NOT NULL,
  fingerprint_id VARCHAR(80),
  rfid_uid       VARCHAR(40),
  entry_time     TIMESTAMPTZ  NOT NULL DEFAULT NOW()
);

CREATE INDEX IF NOT EXISTS idx_att_entry_time ON attendance_records(entry_time DESC);
