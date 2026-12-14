-- Netloom licence server - Copyright (C) 2026 Fatih Yenigün. GPL-3.0-or-later.
-- Addresses are stored only after they proved themselves with a code; pending codes and rate
-- limits are keyed by salted hashes (OTP_PEPPER), so unverified addresses and IPs are not kept.

CREATE TABLE accounts (
    id            TEXT PRIMARY KEY,                 -- random, 32 hex digits
    email         TEXT NOT NULL UNIQUE,             -- lower case
    plan          TEXT NOT NULL DEFAULT 'free'      -- 'free' | 'pro' (lifetime grant)
                  CHECK (plan IN ('free', 'pro')),
    pro_source    TEXT,                             -- 'admin', 'web', 'gift' ...
    student_until INTEGER,                          -- unix seconds, NULL = never a student
    student_years INTEGER NOT NULL DEFAULT 0,       -- yearly student grants so far
    created_at    INTEGER NOT NULL,
    updated_at    INTEGER NOT NULL
);

CREATE TABLE sessions (
    token_hash    TEXT PRIMARY KEY,                 -- SHA-256 of the session token
    account_id    TEXT NOT NULL REFERENCES accounts(id) ON DELETE CASCADE,
    device        TEXT NOT NULL DEFAULT '',
    created_at    INTEGER NOT NULL,
    last_used_at  INTEGER NOT NULL
);

CREATE INDEX sessions_account ON sessions(account_id);

CREATE TABLE otp_codes (
    id            TEXT PRIMARY KEY,                 -- keyed hash of purpose + address
    code_hash     TEXT NOT NULL,
    expires_at    INTEGER NOT NULL,
    attempts      INTEGER NOT NULL DEFAULT 0,
    sent_at       INTEGER NOT NULL
);

CREATE TABLE rate_limits (
    id            TEXT PRIMARY KEY,                 -- keyed hash of the limit + IP or address
    window_start  INTEGER NOT NULL,
    count         INTEGER NOT NULL
);
