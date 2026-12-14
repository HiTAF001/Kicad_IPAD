-- Netloom licence server - Copyright (C) 2026 Fatih Yenigün. GPL-3.0-or-later.
-- Master keys (the lifetime "master" plan) and sign-in with Apple, Google and GitHub.

-- Keys are stored only as SHA-256 of the normalised key (src/master.ts) and seeded at setup
-- (scripts/seed-master-keys.mjs or the admin endpoint); the keys themselves never reach the server.
CREATE TABLE master_keys (
    label         TEXT PRIMARY KEY,
    key_hash      TEXT NOT NULL UNIQUE,
    bound_email   TEXT,                   -- the first address that redeemed it
    bound_at      INTEGER,
    revoked_at    INTEGER,
    created_at    INTEGER NOT NULL
);

CREATE INDEX master_keys_email ON master_keys(bound_email);

-- An account signed in through a provider; accounts are linked by verified email.
CREATE TABLE identities (
    provider      TEXT NOT NULL,          -- 'apple' | 'google' | 'github'
    subject       TEXT NOT NULL,          -- the provider's user id
    account_id    TEXT NOT NULL REFERENCES accounts(id) ON DELETE CASCADE,
    email         TEXT NOT NULL,
    apple_refresh TEXT,                   -- encrypted Apple refresh token, to revoke on deletion
    created_at    INTEGER NOT NULL,
    PRIMARY KEY (provider, subject)
);

CREATE INDEX identities_account ON identities(account_id);

-- A web sign-in in progress (10 minutes), bound to the client's verifier (PKCE-like).
CREATE TABLE oauth_states (
    state_hash    TEXT PRIMARY KEY,
    provider      TEXT NOT NULL,
    challenge     TEXT NOT NULL,          -- base64url SHA-256 of the client's verifier
    return_to     TEXT NOT NULL,
    expires_at    INTEGER NOT NULL
);

-- The one-time result of a web sign-in (5 minutes), redeemed with the verifier.
CREATE TABLE login_tickets (
    ticket_hash   TEXT PRIMARY KEY,
    provider      TEXT NOT NULL,
    subject       TEXT NOT NULL,
    email         TEXT NOT NULL,
    challenge     TEXT NOT NULL,
    return_to     TEXT NOT NULL,
    expires_at    INTEGER NOT NULL
);
