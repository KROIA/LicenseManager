CREATE TABLE IF NOT EXISTS licenses (
  license_hash TEXT PRIMARY KEY,          -- lowercase hex SHA-256 of the license id
  name         TEXT NOT NULL DEFAULT '',
  data         TEXT NOT NULL DEFAULT '{}', -- JSON object string -> string
  seats        INTEGER NOT NULL DEFAULT 1,
  valid_from   TEXT NOT NULL DEFAULT '',
  valid_until  TEXT NOT NULL DEFAULT '',  -- '' = no end
  revoked      INTEGER NOT NULL DEFAULT 0,
  created_at   TEXT NOT NULL
);
CREATE TABLE IF NOT EXISTS activations (
  license_hash TEXT NOT NULL,
  hardware_id  TEXT NOT NULL,
  first_seen   TEXT NOT NULL,
  last_seen    TEXT NOT NULL,
  PRIMARY KEY (license_hash, hardware_id)
);
-- optional PC list of a license; no rows = any PC (up to the seats)
CREATE TABLE IF NOT EXISTS allowed_hardware (
  license_hash TEXT NOT NULL,
  hardware_id  TEXT NOT NULL,
  PRIMARY KEY (license_hash, hardware_id)
);
CREATE TABLE IF NOT EXISTS releases (
  license_hash TEXT NOT NULL,
  released_at  TEXT NOT NULL
);
CREATE INDEX IF NOT EXISTS releases_by_license ON releases (license_hash, released_at);
-- request log for abuse checks (no IP, no country); trimmed to LOG_MAX_ROWS by the Worker, downloaded and cleared by the tool; not part of the backup
CREATE TABLE IF NOT EXISTS requests (
  id           INTEGER PRIMARY KEY AUTOINCREMENT, -- never reused: gaps show lost rows
  at           TEXT NOT NULL,
  license_hash TEXT NOT NULL DEFAULT '',
  hardware_id  TEXT NOT NULL DEFAULT '',
  endpoint     TEXT NOT NULL,                      -- lease | release | status
  result       TEXT NOT NULL                       -- ok or the error code
);
