// SPDX-License-Identifier: GPL-3.0-or-later
// Receives the reports of Help > Report a Bug and passes them on by e-mail (Cloudflare Worker + Resend).
// It keeps nothing. The key and the address are secrets of the Worker: the program never carries them.

const MAX_BODY = 3 * 1024 * 1024;
const MAX_PICTURES = 4;

const answer = (status, error) =>
  new Response(JSON.stringify(error ? { error } : { ok: true }), {
    status,
    headers: { "content-type": "application/json" },
  });

const text = (value, max) => (typeof value === "string" ? value.slice(0, max) : "");

export default {
  async fetch(request, env) {
    if (request.method !== "POST") return answer(405, "POST only");
    if (Number(request.headers.get("content-length") || 0) > MAX_BODY) return answer(413, "too large");
    const from = request.headers.get("cf-connecting-ip") || "unknown";
    const { success } = await env.LIMITER.limit({ key: from });
    if (!success) return answer(429, "too many reports");

    const body = await request.text();
    if (body.length > MAX_BODY) return answer(413, "too large");
    let report;
    try {
      report = JSON.parse(body);
    } catch {
      return answer(400, "not JSON");
    }
    const what = text(report?.what, 10000).trim();
    if (!what) return answer(400, "empty report");

    // A JPEG in base64 starts with /9j/. Anything else is left out, so no other kind of file gets through.
    const pictures = (Array.isArray(report.pictures) ? report.pictures : [])
      .slice(0, MAX_PICTURES)
      .filter((p) => typeof p === "string" && p.startsWith("/9j/"));
    const contact = text(report.contact, 200).trim();
    const version = text(report.version, 80).replace(/\s+/g, " ");
    const log = text(report.log, 61000);

    const mail = {
      from: env.REPORT_FROM,
      to: [env.REPORT_TO],
      subject: `[UTAU FLOSS ${version}] ${what.replace(/\s+/g, " ").slice(0, 70)}`,
      text: `${what}\n\n--\nUTAU FLOSS ${version}\n${text(report.system, 200)}\nE-mail: ${contact || "-"}\n`,
      attachments: pictures.map((content, i) => ({ filename: `picture-${i + 1}.jpg`, content })),
    };
    if (/^[^\s@<>,;]+@[^\s@<>,;]+\.[^\s@<>,;]+$/.test(contact)) mail.reply_to = contact;
    if (log) mail.text += `\n${log}\n`;

    const sent = await fetch("https://api.resend.com/emails", {
      method: "POST",
      headers: {
        authorization: `Bearer ${env.RESEND_API_KEY}`,
        "content-type": "application/json",
        "user-agent": "utau-floss-report",
      },
      body: JSON.stringify(mail),
    });
    if (!sent.ok) {
      console.error("Resend answered", sent.status); // the status only: reports are not logged
      return answer(502, "not sent");
    }
    return answer(200);
  },
};
