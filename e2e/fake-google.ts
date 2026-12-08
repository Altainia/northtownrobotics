import * as http from 'node:http';

// A fake Google for the e2e suite (spec 2026-12-08-google-sign-in, Testing).
//
// Google cannot be reached from the suite, so the e2e server's three Google
// endpoints point here (NORTHTOWN_E2E_GOOGLE_BASE, test-only, never set in
// production; the server says so on stderr). Playwright's webServer compiles
// it with the suite's own tsc (this machine's Node has no TypeScript support)
// and starts it beside the app:
//
//   node <compiled>/fake-google.js --serve <port>
//
// It is just enough OAuth for Wt's exchange: /authorize redirects straight
// back to the app's redirect endpoint with a code and the state (no sign-in
// page), /token answers that code with an access token and an UNSIGNED ID
// token (alg none) carrying `sub` and `auth_time`, and /userinfo answers the
// access token with `sub` and `email`. Wt reads the identity from the ID
// token when it can decode it, else from /userinfo: both say the same.
//
// The identity handed out is the last one a test set with POST /__set
// (setGoogleIdentity below). It is ONE identity for the whole server, so a
// spec that sets one and then signs in must not race another worker doing
// the same: such specs run serially in one file. GET /__last says what the
// last /authorize asked for: whether it carried prompt=login and max_age=0,
// the fresh sign-in a proof requires.
//
// Imported by playwright.config.ts and specs for the helpers alone; it listens
// only when run with --serve.

export const FAKE_GOOGLE_PORT = 9123;
export const fakeGoogleBase = `http://127.0.0.1:${FAKE_GOOGLE_PORT}`;

export type FakeGoogleIdentity = {
  sub: string;
  email: string;
  // When Google says the person signed in, epoch seconds. Defaults to the
  // moment of /token, a fresh sign-in.
  auth_time?: number;
  // Answer /authorize with error=access_denied, as Google does when the
  // person cancels.
  refuse?: boolean;
};

export type FakeGoogleAuthorization = {
  // How many /authorize requests the fake has seen.
  count: number;
  prompt_login: boolean;
  max_age_zero: boolean;
  prompt: string | null;
  max_age: string | null;
};

// Sets the identity the next exchanges hand out.
export async function setGoogleIdentity(identity: FakeGoogleIdentity): Promise<void> {
  const response = await fetch(`${fakeGoogleBase}/__set`, {
    method: 'POST',
    headers: { 'Content-Type': 'application/json' },
    body: JSON.stringify(identity),
  });
  if (!response.ok) {
    throw new Error(`fake Google refused /__set: ${response.status} ${await response.text()}`);
  }
}

// What the last /authorize request asked for.
export async function lastAuthorization(): Promise<FakeGoogleAuthorization> {
  const response = await fetch(`${fakeGoogleBase}/__last`);
  if (!response.ok) {
    throw new Error(`fake Google refused /__last: ${response.status}`);
  }
  return (await response.json()) as FakeGoogleAuthorization;
}

function base64url(text: string): string {
  return Buffer.from(text, 'utf8').toString('base64url');
}

function readBody(request: http.IncomingMessage): Promise<string> {
  return new Promise((resolve, reject) => {
    const chunks: Buffer[] = [];
    request.on('data', (chunk: Buffer) => chunks.push(chunk));
    request.on('end', () => resolve(Buffer.concat(chunks).toString('utf8')));
    request.on('error', reject);
  });
}

function sendJson(response: http.ServerResponse, status: number, value: unknown): void {
  const body = JSON.stringify(value);
  response.writeHead(status, {
    'Content-Type': 'application/json',
    'Content-Length': Buffer.byteLength(body),
    'Cache-Control': 'no-store',
  });
  response.end(body);
}

function isIdentity(value: unknown): value is FakeGoogleIdentity {
  if (typeof value !== 'object' || value === null) {
    return false;
  }
  const v = value as Record<string, unknown>;
  return (
    typeof v.sub === 'string' &&
    v.sub !== '' &&
    typeof v.email === 'string' &&
    (v.auth_time === undefined || (typeof v.auth_time === 'number' && Number.isFinite(v.auth_time))) &&
    (v.refuse === undefined || typeof v.refuse === 'boolean')
  );
}

export function startFakeGoogle(port: number): http.Server {
  let identity: FakeGoogleIdentity = { sub: 'fake-google-default', email: 'default@example.invalid' };
  let last: FakeGoogleAuthorization = {
    count: 0,
    prompt_login: false,
    max_age_zero: false,
    prompt: null,
    max_age: null,
  };
  // code -> the identity it was issued for (snapshotted, so a /__set between
  // the redirect and the token request does not change the answer).
  const codes = new Map<string, FakeGoogleIdentity>();
  // access token -> identity, for /userinfo.
  const tokens = new Map<string, FakeGoogleIdentity>();
  let serial = 0;

  const server = http.createServer(async (request, response) => {
    try {
      const url = new URL(request.url ?? '/', `http://127.0.0.1:${port}`);

      if (url.pathname === '/__health') {
        sendJson(response, 200, { ok: true });
        return;
      }

      if (url.pathname === '/__set' && request.method === 'POST') {
        const parsed: unknown = JSON.parse(await readBody(request));
        if (!isIdentity(parsed)) {
          sendJson(response, 400, { error: 'expected {sub, email, auth_time?, refuse?}' });
          return;
        }
        identity = { ...parsed };
        sendJson(response, 200, { ok: true });
        return;
      }

      if (url.pathname === '/__last') {
        sendJson(response, 200, last);
        return;
      }

      if (url.pathname === '/authorize') {
        const prompt = url.searchParams.get('prompt');
        const maxAge = url.searchParams.get('max_age');
        last = {
          count: last.count + 1,
          prompt_login: prompt === 'login',
          max_age_zero: maxAge === '0',
          prompt,
          max_age: maxAge,
        };
        const redirectUri = url.searchParams.get('redirect_uri');
        const state = url.searchParams.get('state');
        if (redirectUri === null || state === null || url.searchParams.get('response_type') !== 'code') {
          sendJson(response, 400, { error: 'invalid_request' });
          return;
        }
        const back = new URL(redirectUri);
        if (identity.refuse) {
          back.searchParams.set('error', 'access_denied');
        } else {
          serial += 1;
          const code = `code-${serial}-${Math.random().toString(36).slice(2)}`;
          codes.set(code, { ...identity });
          back.searchParams.set('code', code);
        }
        back.searchParams.set('state', state);
        response.writeHead(302, { Location: back.toString(), 'Cache-Control': 'no-store' });
        response.end();
        return;
      }

      if (url.pathname === '/token' && request.method === 'POST') {
        const form = new URLSearchParams(await readBody(request));
        const code = form.get('code') ?? '';
        const who = codes.get(code);
        if (who === undefined || form.get('grant_type') !== 'authorization_code') {
          sendJson(response, 400, { error: 'invalid_grant' });
          return;
        }
        codes.delete(code);
        const now = Math.floor(Date.now() / 1000);
        const accessToken = `access-${code}`;
        tokens.set(accessToken, who);
        const idToken = [
          base64url(JSON.stringify({ alg: 'none', typ: 'JWT' })),
          base64url(
            JSON.stringify({
              iss: 'https://accounts.google.com',
              aud: 'e2e-client',
              sub: who.sub,
              email: who.email,
              email_verified: true,
              iat: now,
              exp: now + 3600,
              auth_time: who.auth_time ?? now,
            }),
          ),
          '',
        ].join('.');
        sendJson(response, 200, {
          access_token: accessToken,
          token_type: 'Bearer',
          expires_in: 3600,
          scope: 'openid email profile',
          id_token: idToken,
        });
        return;
      }

      if (url.pathname === '/userinfo') {
        const auth = request.headers.authorization ?? '';
        const who = tokens.get(auth.replace(/^Bearer\s+/i, ''));
        if (who === undefined) {
          sendJson(response, 401, { error: 'invalid_token' });
          return;
        }
        sendJson(response, 200, { sub: who.sub, email: who.email, email_verified: true });
        return;
      }

      sendJson(response, 404, { error: 'not_found' });
    } catch (error) {
      sendJson(response, 500, { error: String(error) });
    }
  });
  server.listen(port, '127.0.0.1');
  return server;
}

if (process.argv.includes('--serve')) {
  const portArgument = process.argv[process.argv.indexOf('--serve') + 1];
  const port = portArgument === undefined ? FAKE_GOOGLE_PORT : Number(portArgument);
  startFakeGoogle(port);
  process.stdout.write(`fake Google listening on http://127.0.0.1:${port}\n`);
}
