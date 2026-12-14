// Netloom licence server - Copyright (C) 2026 Fatih Yenigün. GPL-3.0-or-later.
//
// The website: its pages, the account page's endpoints (devices, sign-out) and web sales through
// the dev checkout (orders paid, repeated, refunded, out of order).

import assert from "node:assert/strict";
import { readFileSync } from "node:fs";
import { DatabaseSync } from "node:sqlite";
import { describe, test } from "node:test";
import { DEV_SIGNATURE_HEADER, signDevWebhook } from "../src/checkout.ts";
import { markdownToHtml } from "../src/markdown.ts";
import { PRIVACY_MD } from "../src/privacy-text.ts";
import { SITE_PATHS } from "../src/site.ts";
import { ADMIN, setup } from "./harness.ts";
import type { Setup } from "./harness.ts";

const SECRET = "dev-webhook-secret-0123456789";
const SALES = { DEV_MODE: "1", CHECKOUT_PROVIDER: "dev", CHECKOUT_WEBHOOK_SECRET: SECRET, ADMIN_TOKEN: ADMIN };

function nonceOf(page: { headers: Headers }): string {
    return /'nonce-([^']+)'/.exec(page.headers.get("content-security-policy")!)![1];
}

async function webhook(s: Setup, type: string, order: Record<string, unknown>,
                       options: { secret?: string; at?: number } = {}) {
    const body = JSON.stringify({ type, order });
    const signature = await signDevWebhook(options.secret ?? SECRET, body, options.at ?? s.clock.t);
    return s.call("POST", "/v1/checkout/webhook", body, { [DEV_SIGNATURE_HEADER]: signature });
}

async function accountOf(s: Setup, session: string) {
    const answer = await s.call("GET", "/v1/account", undefined, s.bearer(session));
    assert.equal(answer.status, 200, JSON.stringify(answer.body));
    return answer.body;
}

describe("website pages", () => {
    test("every page, in both languages", async () => {
        const s = setup();

        for (const [path, { lang }] of Object.entries(SITE_PATHS)) {
            const page = await s.call("GET", `/${path}`);
            assert.equal(page.status, 200, path);
            assert.match(page.headers.get("content-type")!, /text\/html/);
            assert.match(page.body, new RegExp(`<html lang="${lang ?? "en"}">`), path);
            assert.match(page.body, new RegExp(`<style nonce="${nonceOf(page)}">`), path);
            assert.match(page.headers.get("content-security-policy")!, /default-src 'none'/);
            assert.equal(page.headers.get("x-frame-options"), "DENY");
            assert.match(page.body, /href="\/kosullar"|href="\/terms"/, `${path}: footer`);

            const robots = /<meta name="robots" content="noindex">/.test(page.body);
            assert.equal(robots, path === "hesap" || path === "account", `${path}: robots`);
        }

        const tr = await s.call("GET", "/", undefined, { "accept-language": "tr-TR,tr;q=0.9,en;q=0.8" });
        assert.match(tr.body, /<html lang="tr">/);
        assert.equal(tr.headers.get("vary"), "accept-language");
        assert.match((await s.call("GET", "/", undefined, { "accept-language": "de-DE" })).body, /<html lang="en">/);

        // the licence pages share the frame now
        const student = await s.call("GET", "/ogrenci");
        assert.match(student.body, /<nav class="site"/);
        assert.match(student.body, /href="\/student" lang="en">English</);
        assert.match(student.body, new RegExp(`<script nonce="${nonceOf(student)}">`));

        for (const path of ["/toString", "/constructor", "/hesap/", "/en/x"]) {
            assert.equal((await s.call("GET", path)).status, 404, path);
        }
    });

    test("sales closed: no buy button, no provider named", async () => {
        const s = setup();
        const pricing = (await s.call("GET", "/fiyat")).body;
        assert.match(pricing, /24,99 USD/);
        assert.match(pricing, /Satış, ilk Pro özelliğiyle birlikte açılacak/);
        assert.doesNotMatch(pricing, /\?buy=1/);
        assert.match((await s.call("GET", "/terms")).body, /Sales are not open yet/);

        const account = await s.call("GET", "/hesap");
        assert.match(account.body, /"sales":false/);
        assert.match(account.body, /"path":"hesap"/);
        assert.doesNotMatch(account.body, /data-provider="/, "no Google or GitHub buttons while they are off");
        assert.match(account.body, new RegExp(`<script nonce="${nonceOf(account)}">`));
    });

    test("sales open: the merchant is named", async () => {
        const s = setup(SALES);
        assert.match((await s.call("GET", "/pricing")).body, /href="\/account\?buy=1"/);
        assert.match((await s.call("GET", "/kosullar")).body, /Netloom test checkout/);
        assert.match((await s.call("GET", "/account")).body, /"sales":true/);
    });

    test("the privacy page is PRIVACY.md", async () => {
        const source = readFileSync(new URL("../../../PRIVACY.md", import.meta.url), "utf8").replace(/\r\n/g, "\n");
        assert.equal(PRIVACY_MD, source, "src/privacy-text.ts is out of date: npm run sync-privacy");

        const s = setup();
        const en = (await s.call("GET", "/privacy")).body;
        assert.match(en, /<h1>Netloom privacy policy<\/h1>/);
        assert.match(en, /<h2>The Netloom website<\/h2>/);
        assert.doesNotMatch(en, /Türkçesi aşağıda|gizlilik politikası/);
        assert.match(en, /<a href="mailto:seyhanlabs@gmail.com">/);

        const tr = (await s.call("GET", "/gizlilik")).body;
        assert.match(tr, /<h1>Netloom gizlilik politikası<\/h1>/);
        assert.match(tr, /<h2>Netloom web sitesi<\/h2>/);
        assert.doesNotMatch(tr, /The Netloom website/);
    });

    test("markdown", () => {
        assert.equal(markdownToHtml("# A <b>\n\n*x* and **y**\nz\n\n- one\n  two\n- three https://a.example/x.\n\n---\n\n"
                                    + "ask me@example.com"),
                     "<h1>A &lt;b&gt;</h1>\n<p><em>x</em> and <strong>y</strong> z</p>\n"
                     + "<ul><li>one two</li><li>three <a href=\"https://a.example/x\">https://a.example/x</a>.</li></ul>\n"
                     + "<p>ask <a href=\"mailto:me@example.com\">me@example.com</a></p>");
    });
});

describe("account page", () => {
    test("devices: list, sign one out, the current one is marked", async () => {
        const s = setup();
        const web = (await s.signIn("ada@example.com", "Web · Chrome, Windows")).body.session;
        s.clock.t += 61;
        const ipad = (await s.signIn("ada@example.com", "iPad")).body.session;
        const other = (await s.signIn("bob@example.com", "iPad")).body.session;

        const info = await accountOf(s, web);
        assert.equal(info.account.email, "ada@example.com");
        assert.equal(info.account.plan, "free");
        assert.deepEqual(info.orders, []);
        assert.equal(info.sessions.length, 2);
        assert.deepEqual(info.sessions.map((x: any) => [x.device, x.current]),
                         [["Web · Chrome, Windows", true], ["iPad", false]]);

        for (const session of info.sessions) {
            assert.match(session.id, /^[0-9a-f]{24}$/);
            assert.equal(session.token_hash, undefined);
        }

        const ipadId = info.sessions[1].id;
        const bobId = (await accountOf(s, other)).sessions[0].id;

        // another account's device cannot be signed out from here
        assert.equal((await s.call("POST", "/v1/account/sessions/revoke", { id: bobId }, s.bearer(web))).status, 404);
        assert.equal((await s.call("POST", "/v1/account/sessions/revoke", { id: "x" }, s.bearer(web))).status, 400);
        assert.equal((await s.call("POST", "/v1/account/sessions/revoke", { id: ipadId })).status, 401);

        assert.equal((await s.call("POST", "/v1/account/sessions/revoke", { id: ipadId }, s.bearer(web))).status, 200);
        assert.equal((await s.call("GET", "/v1/account", undefined, s.bearer(ipad))).status, 401);
        assert.equal((await s.call("POST", "/v1/account/sessions/revoke", { id: ipadId }, s.bearer(web))).status, 404);
        assert.equal((await accountOf(s, web)).sessions.length, 1);
        assert.equal((await accountOf(s, other)).sessions.length, 1);
        assert.equal((await s.call("GET", "/v1/account")).status, 401);
    });

    test("sessions made before the website get an id", () => {
        const db = new DatabaseSync(":memory:");
        const dir = new URL("../migrations/", import.meta.url);
        db.exec(readFileSync(new URL("0001_init.sql", dir), "utf8"));
        db.exec(readFileSync(new URL("0002_master_keys_identities.sql", dir), "utf8"));
        db.exec("INSERT INTO accounts (id, email, created_at, updated_at) VALUES ('a', 'a@example.com', 1, 1)");
        db.exec("INSERT INTO sessions (token_hash, account_id, created_at, last_used_at) VALUES ('h1', 'a', 1, 1), "
                + "('h2', 'a', 1, 1)");
        db.exec(readFileSync(new URL("0003_web_site.sql", dir), "utf8"));

        const ids = db.prepare("SELECT id FROM sessions").all().map((r: any) => r.id);
        assert.equal(ids.length, 2);
        assert.ok(ids.every((id) => /^[0-9a-f]{24}$/.test(id)));
        assert.notEqual(ids[0], ids[1]);
    });
});

describe("web sales", () => {
    test("closed: no checkout, no webhook, no dev pages", async () => {
        for (const vars of [{}, { CHECKOUT_PROVIDER: "dev", CHECKOUT_WEBHOOK_SECRET: SECRET },
                            { CHECKOUT_PROVIDER: "paddle", CHECKOUT_WEBHOOK_SECRET: SECRET, DEV_MODE: "1" }]) {
            const s = setup(vars);
            const session = (await s.signIn("ada@example.com")).body.session;
            const checkout = await s.call("POST", "/v1/checkout", { lang: "en" }, s.bearer(session));
            assert.equal(checkout.status, 404);
            assert.equal(checkout.body.error, "sales_closed");
            assert.equal((await webhook(s, "order.paid", { id: "ord_1", email: "ada@example.com" })).status, 404);
            assert.equal((await s.call("GET", "/v1/checkout/dev?lang=en")).status, 404);
            assert.equal((await s.call("POST", "/v1/checkout/dev/pay", {}, s.bearer(session))).status, 404);
        }
    });

    test("buying through the dev checkout, then a refund", async () => {
        const s = setup(SALES);
        const session = (await s.signIn("ada@example.com", "Web · Firefox, Linux")).body.session;

        assert.equal((await s.call("POST", "/v1/checkout", { lang: "en" })).status, 401);

        const checkout = await s.call("POST", "/v1/checkout", { lang: "en" }, s.bearer(session));
        assert.equal(checkout.status, 200, JSON.stringify(checkout.body));
        const url = new URL(checkout.body.url);
        assert.equal(url.origin + url.pathname, "https://license.test/v1/checkout/dev");
        assert.equal(url.searchParams.get("lang"), "en");

        const page = await s.call("GET", `/v1/checkout/dev?lang=en`);
        assert.equal(page.status, 200);
        assert.match(page.body, /\/account\?purchase=done/);

        const paid = await s.call("POST", "/v1/checkout/dev/pay", {}, s.bearer(session));
        assert.equal(paid.status, 200, JSON.stringify(paid.body));

        let info = await accountOf(s, session);
        assert.equal(info.account.plan, "pro");
        assert.equal(info.account.pro_source, "web");
        assert.equal(info.orders.length, 1);
        assert.match(info.orders[0].id, /^ord_[0-9a-f]{16}$/);
        assert.equal(info.orders[0].status, "paid");

        const refresh = await s.call("POST", "/v1/license/refresh", undefined, s.bearer(session));
        assert.equal(refresh.body.account.plan, "pro");

        const again = await s.call("POST", "/v1/checkout", { lang: "en" }, s.bearer(session));
        assert.equal(again.status, 409);
        assert.equal(again.body.error, "already_pro");

        const orderId = info.orders[0].id;
        const accountId = s.db.dump("accounts")[0].id;
        const order = { id: orderId, account_id: accountId, email: "ada@example.com" };

        // the same webhook twice changes nothing
        assert.equal((await webhook(s, "order.paid", order)).status, 200);
        assert.equal(s.db.dump("orders").length, 1);

        // forged, stale or for another secret
        assert.equal((await webhook(s, "order.refunded", order, { secret: "another-secret-0123456789" })).status, 401);
        assert.equal((await webhook(s, "order.refunded", order, { at: s.clock.t - 600 })).status, 401);
        const unsigned = await s.call("POST", "/v1/checkout/webhook", JSON.stringify({ type: "order.refunded", order }));
        assert.equal(unsigned.status, 401);
        assert.equal((await accountOf(s, session)).account.plan, "pro");

        // other events are acknowledged and ignored
        assert.equal((await webhook(s, "customer.updated", order)).status, 200);

        assert.equal((await webhook(s, "order.refunded", order)).status, 200);
        info = await accountOf(s, session);
        assert.equal(info.account.plan, "free");
        assert.equal(info.account.pro_source, null);
        assert.equal(info.orders[0].status, "refunded");

        // a late copy of the payment does not grant it again
        assert.equal((await webhook(s, "order.paid", order)).status, 200);
        assert.equal((await accountOf(s, session)).account.plan, "free");
    });

    test("out of order, gifts, a second order, unknown accounts and deletion", async () => {
        const s = setup(SALES);
        const ada = (await s.signIn("ada@example.com")).body.session;
        const adaId = s.db.dump("accounts")[0].id as string;

        // the refund arrives before the payment
        await webhook(s, "order.refunded", { id: "ord_a1", account_id: adaId });
        await webhook(s, "order.paid", { id: "ord_a1", account_id: adaId, email: "ada@example.com" });
        assert.equal((await accountOf(s, ada)).account.plan, "free");

        // two orders, one refunded: still Pro
        await webhook(s, "order.paid", { id: "ord_a2", account_id: adaId, email: "ada@example.com" });
        await webhook(s, "order.paid", { id: "ord_a3", account_id: adaId, email: "ada@example.com" });
        await webhook(s, "order.refunded", { id: "ord_a2", account_id: adaId });
        assert.equal((await accountOf(s, ada)).account.plan, "pro");
        await webhook(s, "order.refunded", { id: "ord_a3", account_id: adaId });
        assert.equal((await accountOf(s, ada)).account.plan, "free");

        // a gift stays when a web order is refunded
        const grant = await s.call("POST", "/v1/admin/grant", { email: "gift@example.com", plan: "pro", source: "gift" },
                                   s.admin);
        assert.equal(grant.status, 200);
        await webhook(s, "order.paid", { id: "ord_g1", email: "gift@example.com" });
        await webhook(s, "order.refunded", { id: "ord_g1" });
        const gift = await s.call("GET", "/v1/admin/account?email=gift@example.com", undefined, s.admin);
        assert.equal(gift.body.account.plan, "pro");
        assert.equal(gift.body.account.pro_source, "gift");

        // no account id: the buyer's address gets one; an unknown id falls back to the address too
        await webhook(s, "order.paid", { id: "ord_n1", email: "New@Example.com" });
        await webhook(s, "order.paid", { id: "ord_n2", account_id: "0".repeat(32), email: "other@example.com" });

        for (const email of ["new@example.com", "other@example.com"]) {
            const answer = await s.call("GET", `/v1/admin/account?email=${email}`, undefined, s.admin);
            assert.equal(answer.body.account.plan, "pro", email);
            assert.equal(answer.body.account.pro_source, "web", email);
        }

        // neither: kept for a hand grant
        await webhook(s, "order.paid", { id: "ord_x1" });
        const orphan = s.db.dump("orders").find((o) => o.id === "dev:ord_x1");
        assert.deepEqual([orphan?.account_id, orphan?.status], [null, "paid"]);

        // deleting the account keeps the order, without the account
        assert.equal((await s.call("POST", "/v1/account/delete", undefined, s.bearer(ada))).status, 200);
        const kept = s.db.dump("orders").filter((o) => String(o.id).startsWith("dev:ord_a"));
        assert.equal(kept.length, 3);
        assert.ok(kept.every((o) => o.account_id === null));
    });
});
