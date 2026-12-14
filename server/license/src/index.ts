// Netloom licence server - Copyright (C) 2026 Fatih Yenigün. GPL-3.0-or-later.
//
// Cloudflare Worker entry: HTTP requests and the daily clean-up.

import { cleanup, handle } from "./app.ts";
import { mailerFromEnv } from "./mail.ts";
import type { Env } from "./types.ts";

const now = () => Math.floor(Date.now() / 1000);

export default {
    fetch(request: Request, env: Env): Promise<Response> {
        return handle(request, env, { now, mailer: mailerFromEnv(env), fetch: (input, init) => fetch(input, init) });
    },

    async scheduled(_event: unknown, env: Env): Promise<void> {
        await cleanup(env.DB, now());
    },
};
