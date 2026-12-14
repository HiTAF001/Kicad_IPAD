// Netloom licence server - Copyright (C) 2026 Fatih Yenigün. GPL-3.0-or-later.
//
// Copies PRIVACY.md (repository root) into src/privacy-text.ts, which the website's privacy page
// shows, so there is one privacy policy. Run after editing PRIVACY.md: npm run sync-privacy
// (npm test fails while the copy is out of date).

import { readFileSync, writeFileSync } from "node:fs";

const source = readFileSync(new URL("../../../PRIVACY.md", import.meta.url), "utf8").replace(/\r\n/g, "\n");
const out = "// Generated from PRIVACY.md by scripts/sync-privacy.mjs (npm run sync-privacy). Do not edit.\n\n"
    + `export const PRIVACY_MD = ${JSON.stringify(source)};\n`;

writeFileSync(new URL("../src/privacy-text.ts", import.meta.url), out);
console.log(`src/privacy-text.ts: ${source.length} characters from PRIVACY.md`);
