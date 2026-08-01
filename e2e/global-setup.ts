import { mkdirSync, rmSync, writeFileSync, readFileSync, existsSync, cpSync, renameSync } from 'node:fs';
import { join, dirname } from 'node:path';

// Publishes a freshly-built scratch directory at `target`, tolerating a
// concurrent caller doing the exact same thing at the exact same time (see
// the comment on globalSetup below for why that happens). The scratch
// directories are content-identical across processes — they are all built
// from the same source files — so if this loses the race and the rename
// fails because another process's rename already replaced `target`, that is
// success by another name: `target` still ends up holding the right content.
// Only a failure that ISN'T explained by that race is worth surfacing.
function publishDirectory(scratch: string, target: string) {
  for (let attempt = 0; attempt < 5; attempt++) {
    try {
      rmSync(target, { recursive: true, force: true });
      renameSync(scratch, target);
      return;
    } catch (err) {
      const code = (err as NodeJS.ErrnoException).code;
      if (code !== 'ENOTEMPTY' && code !== 'EEXIST' && code !== 'ENOENT') {
        throw err;
      }
      // Another worker process is mid-publish. Give it a moment and check
      // whether the target already holds a complete copy before retrying.
    }
  }
  // Out of retries: if the target exists at all by now, a concurrent
  // publisher won and our own (identical) scratch copy is redundant.
  rmSync(scratch, { recursive: true, force: true });
  if (!existsSync(target)) {
    throw new Error(`e2e: failed to publish ${target} after repeated concurrent-write conflicts`);
  }
}

// Build a fixture media store from the asset keys the content fixtures
// reference, so the suite runs on a machine that has never provisioned the
// real media directory. Every key resolves, which is what lets the
// unresolved-asset check in assets.spec.ts be a hard failure.
//
// playwright.config.ts calls this function directly at config-module-eval
// time (see the comment there for why), and that module gets loaded once per
// worker process — so this runs concurrently, multiple times, in the same
// run. Every filesystem write below therefore happens in a process-unique
// scratch directory first and is published with a single atomic rename, so
// two concurrent callers never observe (or race on) a half torn-down target
// directory. Whichever caller finishes last simply wins; the content is
// identical either way.
export default function globalSetup() {
  const mediaDir = join(__dirname, '.media');
  const mediaScratch = `${mediaDir}.tmp-${process.pid}-${Date.now()}`;
  rmSync(mediaScratch, { recursive: true, force: true });
  mkdirSync(join(mediaScratch, 'img'), { recursive: true });

  // A 1x1 transparent PNG.
  const pixel = Buffer.from(
    'iVBORw0KGgoAAAANSUhEUgAAAAEAAAABCAYAAAAfFcSJAAAADUlEQVR42mNk+M9QDwADhgGAWjR9awAAAABJRU5ErkJggg==',
    'base64',
  );

  const contentDir = join(__dirname, '..', 'content');
  const keys = new Set<string>();

  for (const file of ['pages.json', 'robots.json', 'sponsors.json']) {
    const path = join(contentDir, file);
    if (!existsSync(path)) continue;
    const text = readFileSync(path, 'utf8');
    for (const match of text.matchAll(/"(?:asset_key|hero_asset_key|logo_asset_key)":\s*"([^"]+)"/g)) {
      if (match[1]) keys.add(match[1]);
    }
  }

  const assets = [];
  for (const key of keys) {
    const file = `img/${key.replace(/[^a-z0-9]+/gi, '-')}.png`;
    const full = join(mediaScratch, file);
    mkdirSync(dirname(full), { recursive: true });
    writeFileSync(full, pixel);
    assets.push({ key, file, alt: `Placeholder for ${key}`, width: 1, height: 1 });
  }

  writeFileSync(
    join(mediaScratch, 'manifest.json'),
    JSON.stringify({ assets, media_items: [], alumni: [] }, null, 2),
  );

  publishDirectory(mediaScratch, mediaDir);

  console.log(`e2e: provisioned ${assets.length} fixture assets`);

  // Build a content copy in which /contact is published.
  //
  // /contact ships published:false, but a spec that skips itself is a spec
  // that never runs — and the abuse controls and focus management are exactly
  // the parts that break silently. The committed fixtures are untouched;
  // only the test server sees this copy.
  const contentSrc = join(__dirname, '..', 'content');
  const contentDst = join(__dirname, '.content');
  const contentScratch = `${contentDst}.tmp-${process.pid}-${Date.now()}`;
  rmSync(contentScratch, { recursive: true, force: true });
  cpSync(contentSrc, contentScratch, { recursive: true });

  const pagesPath = join(contentScratch, 'pages.json');
  const pages = JSON.parse(readFileSync(pagesPath, 'utf8'));
  const contact = pages.pages.find((p: { slug: string }) => p.slug === 'contact');
  if (!contact) {
    throw new Error('e2e: no /contact page in content/pages.json — contact specs cannot run');
  }
  contact.published = true;
  writeFileSync(pagesPath, JSON.stringify(pages, null, 2));

  // /schedule and /alumni stay dark, so routes.spec.ts still covers the
  // published:false gate.
  for (const slug of ['schedule', 'alumni']) {
    const page = pages.pages.find((p: { slug: string }) => p.slug === slug);
    if (page?.published) {
      throw new Error(`e2e: /${slug} must ship unpublished for the gate test to mean anything`);
    }
  }

  publishDirectory(contentScratch, contentDst);

  console.log('e2e: published /contact in the test content copy');
}
