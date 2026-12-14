// Netloom licence server - Copyright (C) 2026 Fatih Yenigün. GPL-3.0-or-later.
//
// Selling Pro on the website through a payment provider that is the merchant of record (it sells,
// invoices and pays the tax). The server talks to the provider only through CheckoutProvider, so
// choosing one (Paddle, Polar ...) means writing its adapter and nothing else:
//   createCheckout  the provider's checkout for one account; the browser is sent to its URL
//   readWebhook     checks the signature of a webhook and turns it into paid / refunded events
// Sales stay closed while CHECKOUT_PROVIDER is empty. "dev" is a stand-in checkout for local
// development and the tests; it works only with DEV_MODE = "1".

import { timingSafeEqual, toHex } from "./crypto.ts";
import type { Fetch } from "./jwt.ts";
import type { Env } from "./types.ts";

export interface CheckoutRequest {
    accountId: string;
    email: string;
    lang: "tr" | "en";
    /** where the provider sends the buyer back to (the account page) */
    successUrl: string;
    cancelUrl: string;
}

export interface CheckoutEvent {
    /** "refunded" also stands for a chargeback or any other full reversal */
    kind: "paid" | "refunded";
    /** the provider's id of the order (e.g. a Paddle transaction, a Polar order) */
    orderId: string;
    /** the account the checkout was made for (its custom data); null when unknown */
    accountId: string | null;
    /** the buyer's address at the provider */
    email: string | null;
}

export interface CheckoutProvider {
    /** short name, part of the stored order ids: "paddle", "polar", "dev" */
    name: string;
    /** the merchant of record, as the terms of sale name it: "Paddle.com" */
    merchant: string;
    createCheckout(request: CheckoutRequest, fetch: Fetch): Promise<{ url: string }>;
    /** null when the signature does not check out; [] when the webhook is not about a Pro order */
    readWebhook(headers: Headers, body: string, now: number): Promise<CheckoutEvent[] | null>;
}

export class CheckoutError extends Error {}

/** The provider CHECKOUT_PROVIDER asks for, or null (sales closed) when it is empty or not set up. */
export function checkoutFromEnv(env: Env): CheckoutProvider | null {
    const name = env.CHECKOUT_PROVIDER?.trim().toLowerCase() ?? "";
    const secret = env.CHECKOUT_WEBHOOK_SECRET?.trim() ?? "";

    if (!name) {
        return null;
    }

    if (name === "dev") {
        if (env.DEV_MODE !== "1" || secret.length < 16) {
            console.error("licence server: the dev checkout needs DEV_MODE = 1 and CHECKOUT_WEBHOOK_SECRET");
            return null;
        }

        return devCheckout(secret);
    }

    // Paddle and Polar adapters are written once a provider is chosen (server/license/README.md)
    console.error(`licence server: unknown CHECKOUT_PROVIDER "${name}"; sales stay closed`);
    return null;
}

// MARK: - HMAC

async function hmacHex(secret: string, text: string): Promise<string> {
    const encoder = new TextEncoder();
    const key = await crypto.subtle.importKey("raw", encoder.encode(secret), { name: "HMAC", hash: "SHA-256" },
                                              false, ["sign"]);
    return toHex(await crypto.subtle.sign("HMAC", key, encoder.encode(text)));
}

export const DEV_SIGNATURE_HEADER = "x-netloom-signature";
const SIGNATURE_TOLERANCE = 300;

/** "t=<unix seconds>,v1=<hex HMAC-SHA256 of '<t>.<body>'>", the dev checkout's webhook signature. */
export async function signDevWebhook(secret: string, body: string, now: number): Promise<string> {
    return `t=${now},v1=${await hmacHex(secret, `${now}.${body}`)}`;
}

// MARK: - The dev checkout

/**
 * A checkout page on this server (/v1/checkout/dev) with "pay" and "cancel" buttons; paying sends
 * a signed webhook to /v1/checkout/webhook as a provider would. Webhook body:
 *   { "type": "order.paid" | "order.refunded", "order": { "id", "account_id", "email" } }
 */
function devCheckout(secret: string): CheckoutProvider {
    return {
        name: "dev",
        merchant: "Netloom test checkout",

        async createCheckout(request) {
            const url = new URL("/v1/checkout/dev", request.successUrl);
            url.searchParams.set("account", request.accountId);
            url.searchParams.set("lang", request.lang);
            return { url: url.toString() };
        },

        async readWebhook(headers, body, now) {
            const match = /^t=(\d{1,12}),v1=([0-9a-f]{64})$/.exec(headers.get(DEV_SIGNATURE_HEADER) ?? "");

            if (!match || Math.abs(now - Number(match[1])) > SIGNATURE_TOLERANCE
                || !timingSafeEqual(await hmacHex(secret, `${match[1]}.${body}`), match[2])) {
                return null;
            }

            let data: { type?: unknown; order?: { id?: unknown; account_id?: unknown; email?: unknown } };

            try {
                data = JSON.parse(body);
            } catch {
                return [];
            }

            const order = data.order ?? {};
            const kind = data.type === "order.paid" ? "paid" : data.type === "order.refunded" ? "refunded" : null;

            if (!kind || typeof order.id !== "string" || !/^[A-Za-z0-9_-]{1,64}$/.test(order.id)) {
                return [];
            }

            return [{
                kind,
                orderId: order.id,
                accountId: typeof order.account_id === "string" ? order.account_id : null,
                email: typeof order.email === "string" ? order.email : null,
            }];
        },
    };
}
