# Bug report service

Receives what people send from **Help > Report a Bug** and passes it on by e-mail, pictures attached. It is a Cloudflare Worker that sends through Resend. It keeps nothing, and the program carries neither the e-mail address nor any key.

## Publishing it

1. Create an account at [Resend](https://resend.com) with the e-mail that should get the reports, and an API key with sending access only. Resend's test address delivers only to the e-mail of its own account, so no domain is needed.
2. Create an account at [Cloudflare](https://dash.cloudflare.com/sign-up).
3. In this folder:

   ```
   npx wrangler login
   npx wrangler deploy
   npx wrangler secret put RESEND_API_KEY
   npx wrangler secret put REPORT_TO
   ```

   `deploy` prints the address of the service. `REPORT_TO` is the e-mail from step 1.
4. Put the address in `kService`, in `src/ui/dialogs/ReportDialog.cpp`. While it is empty the window has no Send button.

## Limits

- Three reports a minute from each address (`wrangler.toml`), approximately. Someone determined can still send junk: if that happens, delete the Worker or lower the limit.
- Four pictures of about 400 KB each. The program shrinks them.
- Only JPEG pictures are passed on.

## Tests

```
node services/bug-report/test.mjs
```
