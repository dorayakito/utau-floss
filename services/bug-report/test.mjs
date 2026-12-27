// SPDX-License-Identifier: GPL-3.0-or-later
// node services/bug-report/test.mjs
import assert from "node:assert/strict";
import worker from "./src/index.js";

let mail, status = 200, allowed = true;
globalThis.fetch = async (url, init) => {
  assert.equal(url, "https://api.resend.com/emails");
  assert.equal(init.headers.authorization, "Bearer key");
  mail = JSON.parse(init.body);
  return new Response("{}", { status });
};
console.error = () => {};
const env = { REPORT_TO: "me@example.com", REPORT_FROM: "a <a@example.com>", RESEND_API_KEY: "key", LIMITER: { limit: async () => ({ success: allowed }) } };
const post = async (body) => (await worker.fetch(new Request("https://x/", { method: "POST", body: typeof body === "string" ? body : JSON.stringify(body) }), env)).status;

assert.equal((await worker.fetch(new Request("https://x/"), env)).status, 405);
assert.equal(await post("{"), 400);
assert.equal(await post("null"), 400);
assert.equal(await post({ what: "  " }), 400);
assert.equal(mail, undefined);

const jpeg = "/9j/" + "A".repeat(100);
assert.equal(await post({ what: "Line one\r\nBcc: x@y.z", contact: "person@example.com", version: "0.1.1", log: "LOG", pictures: [jpeg, "TVqQ", 5, jpeg, jpeg, jpeg] }), 200);
assert.deepEqual(mail.to, ["me@example.com"]);
assert.equal(mail.reply_to, "person@example.com");
assert.ok(!/[\r\n]/.test(mail.subject) && mail.text.includes("LOG"));
assert.deepEqual(mail.attachments.map((a) => a.filename), ["picture-1.jpg", "picture-2.jpg"]);
assert.equal(await post({ what: "x", contact: "a@b.c, d@e.f" }), 200);
assert.equal(mail.reply_to, undefined);

status = 403;
assert.equal(await post({ what: "x" }), 502);
status = 200;
allowed = false;
assert.equal(await post({ what: "x" }), 429);
allowed = true;
assert.equal(await post({ what: "x".repeat(7e6) }), 413);

const big = { what: "x", pictures: Array(4).fill("/9j/" + "A".repeat(546000)) };
const t = process.cpuUsage();
for (let i = 0; i < 20; ++i) await post(big);
const used = process.cpuUsage(t);
console.log("ok;", ((used.user + used.system) / 20000).toFixed(1), "ms of CPU for a report with four full pictures");
