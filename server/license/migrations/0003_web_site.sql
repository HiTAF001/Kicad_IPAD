-- Netloom licence server - Copyright (C) 2026 Fatih Yenigün. GPL-3.0-or-later.
-- The website: an account page that lists signed-in devices and signs them out, and web purchases.

-- A public id for each session, so the account page can sign out one device; the token itself is
-- still stored only as a hash.
ALTER TABLE sessions ADD COLUMN id TEXT;
UPDATE sessions SET id = lower(hex(randomblob(12))) WHERE id IS NULL;
CREATE UNIQUE INDEX sessions_id ON sessions(id);

-- Web purchases through the payment provider (the merchant of record), one row per order. The
-- provider keeps the buyer's details and the invoice; this keeps only what ties an order to Pro.
CREATE TABLE orders (
    id            TEXT PRIMARY KEY,       -- "<provider>:<the provider's order id>"
    account_id    TEXT,                   -- the account it unlocked Pro for; NULL once that is deleted
    status        TEXT NOT NULL CHECK (status IN ('paid', 'refunded')),
    created_at    INTEGER NOT NULL,
    updated_at    INTEGER NOT NULL
);

CREATE INDEX orders_account ON orders(account_id);
