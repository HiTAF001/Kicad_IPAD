// Netloom licence server - Copyright (C) 2026 Fatih Yenigün. GPL-3.0-or-later.
//
// Master keys: NLM-XXXXX-XXXXX-XXXXX-XXXXX-XXXXX, 25 Crockford base32 characters (125 bits).
// A key unlocks the "master" plan (every feature, no expiry) for the first address that redeems
// it on the web page. Only SHA-256 of the normalised key is stored.

import { sha256Hex } from "./crypto.ts";

const CROCKFORD = /^[0-9ABCDEFGHJKMNPQRSTVWXYZ]{25}$/;

/**
 * Upper case; drops '-' and white space and a leading "NLM"; in the body O -> 0 and I, L -> 1
 * (Crockford's readings). Null unless 25 Crockford characters remain. Result: "NLM" + body.
 */
export function normalizeMasterKey(value: unknown): string | null {
    if (typeof value !== "string" || value.length > 80) {
        return null;
    }

    let text = value.toUpperCase().replace(/[\s-]+/g, "");

    if (text.startsWith("NLM")) {
        text = text.slice(3);
    }

    const body = text.replace(/O/g, "0").replace(/[IL]/g, "1");
    return CROCKFORD.test(body) ? "NLM" + body : null;
}

export function hashMasterKey(normalized: string): Promise<string> {
    return sha256Hex(normalized);
}

export const LABEL_PATTERN = /^[A-Za-z0-9][A-Za-z0-9._-]{0,39}$/;
export const HASH_PATTERN = /^[0-9a-f]{64}$/;
