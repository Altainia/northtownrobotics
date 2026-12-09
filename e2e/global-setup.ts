import { mkdirSync, rmSync, writeFileSync, readFileSync, existsSync, cpSync, renameSync } from 'node:fs';
import { join, dirname } from 'node:path';

// The e2e server's wt_config.xml, written below, and the redirect endpoint
// it names: the e2e server's own address (playwright.config.ts's PORT and
// baseURL host), since Google's redirect sends the tab back to it.
export const e2eWtConfigFile = join(__dirname, '.wt_config.xml');
export const e2eGoogleRedirectEndpoint = 'http://localhost:9120/oauth2callback';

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

// The one image key in the fixture media that is referenced and missing — an
// unpublished alumni entry's photo. Exported so admin.spec.ts can find its row.
export const MISSING_ALUMNI_PHOTO = 'fixture.alumni.missing-photo';

// Two files under img/ that NO image-list entry names, so the dashboard's
// unlisted list is populated for the whole run and admin.spec.ts can drive the
// admin-only preview (/unlisted/, src/media/unlisted_resource.cpp) against a
// real one. A real PNG whose name needs percent-encoding (a space and a
// non-ASCII letter), and the macOS litter that a copied media/ tree really
// carries, whose bytes are no image at all. Nothing ever adds either to the
// manifest, so neither leaves this state.
export const UNLISTED_PHOTO = 'img/e2e unlisted photo \u00e9.png';
export const UNLISTED_NOT_IMAGE = 'img/.DS_Store';

// A staff entry with a photo, so the staff section is scanned with a coach's
// photo on its card (a11y-states.spec.ts's "staff section with a photo"). Its
// own person and its own image: Fixture Coach's row is the one admin.spec.ts
// writes to, and Fixture Mentor is removed by its takedown test, so neither
// can hold a photo every worker can rely on for the whole run.
export const STAFF_WITH_PHOTO = 'Fixture Assistant';
export const STAFF_PHOTO_KEY = 'fixture.staff-photo';

// An UNPUBLISHED alumnus whose photo is the gallery's image, which a page
// section or robot already shows too, so /admin/media/people always has a row
// whose photo is "also used elsewhere" (a11y-states.spec.ts). Unpublished, so
// no public page changes; nothing ever deletes or edits it.
export const ALUMNUS_WITH_SHARED_PHOTO = 'Shared Photo Graduate';

// Two staff rows and two alumni rows that exist only for the photo-checkbox
// tests in admin.spec.ts: unticking "Also delete their photo" before a Delete,
// and "Also delete their previous photo if you change it" before a Save, once
// with JavaScript off and once with it on. Without JavaScript Wt's own
// checkbox could not be unticked at all (see src/widgets/form_checkbox.hpp).
// Each test owns its row, so nothing else in the suite names any of them; a
// staff row is consumed by its test's Delete, and global setup writes it again
// on the next run. Appended last, so no other test's row index moves.
// A coach whose photo is a PORTRAIT (2x5), beside STAFF_WITH_PHOTO's square
// one, so public.spec.ts can show that every coach photo fills the same 4:5
// frame whatever shape was uploaded. Nothing writes to either row. Appended
// last among the staff, for the reason the four rows below are.
export const STAFF_WITH_PORTRAIT = 'Fixture Portrait Coach';
export const STAFF_PORTRAIT_KEY = 'fixture.staff-portrait';

export const STAFF_KEEPS_PHOTO_UNSCRIPTED = 'Fixture Keeper Unscripted';
export const STAFF_KEEPS_PHOTO_SCRIPTED = 'Fixture Keeper Scripted';
export const ALUMNUS_KEEPS_PHOTO_UNSCRIPTED = 'Fixture Changer Unscripted';
export const ALUMNUS_KEEPS_PHOTO_SCRIPTED = 'Fixture Changer Scripted';

// An alumnus with no photo, only for admin.spec.ts's test of a person's photo
// words saved without JavaScript; nothing else names it. The test gives it a
// photo and words, and takes the photo away again. Appended last, so no other
// test's row index moves.
export const ALUMNUS_DESCRIBED_UNSCRIPTED = 'Fixture Describer Unscripted';

// Build a fixture media store from the asset keys the content fixtures
// reference, so the suite runs on a machine that has never provisioned the
// real media directory. Every key resolves, which is what lets the
// unresolved-asset check in assets.spec.ts be a hard failure.
//
// playwright.config.ts calls this function directly at config-module-eval
// time (see the comment there for why), and that module is loaded again in
// every worker process — every spec that imports a constant from it loads it
// too. It used to rebuild e2e/.media in each of them, so a worker started to
// replace a failed one published a fresh .media under tests still running in
// the other workers, dropping whatever they had just uploaded: one failure
// became several unrelated ones. So it now runs ONCE per run, in the runner:
// a worker (TEST_WORKER_INDEX is set before a worker loads anything) and any
// process forked after the first run (which inherits SETUP_DONE through its
// environment) return at once. The scratch-and-rename publish below stays,
// for the runner's own two calls (the config-eval call and the globalSetup
// hook, which the guard also folds into one) and for safety.
const SETUP_DONE = 'NORTHTOWN_E2E_GLOBAL_SETUP_DONE';

export default function globalSetup() {
  if (process.env.TEST_WORKER_INDEX !== undefined || process.env[SETUP_DONE] === '1') {
    return;
  }
  process.env[SETUP_DONE] = '1';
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

  // Pages are parsed rather than grepped, so a GALLERY section is skipped: its
  // asset_key is an album name ("2025"), not an image key
  // (content::section_asset_key_is_image), and an image planted under it would
  // sit in the image list as an unused image while hiding the very bug the
  // dashboard's missing-images list must not have — reporting an album as a
  // missing image.
  const pagesFile = join(contentDir, 'pages.json');
  if (existsSync(pagesFile)) {
    const parsed = JSON.parse(readFileSync(pagesFile, 'utf8')) as {
      pages: { sections?: { type?: string; asset_key?: string }[] }[];
    };
    for (const page of parsed.pages) {
      for (const section of page.sections ?? []) {
        if (section.type !== 'gallery' && section.asset_key) keys.add(section.asset_key);
      }
    }
  }
  for (const file of ['robots.json', 'sponsors.json']) {
    const path = join(contentDir, file);
    if (!existsSync(path)) continue;
    const text = readFileSync(path, 'utf8');
    for (const match of text.matchAll(/"(?:hero_asset_key|logo_asset_key)":\s*"([^"]+)"/g)) {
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

  // Fixture staff and alumni, so the tier-2 renderers are scanned POPULATED
  // rather than in their empty state. docs/known-issues.md calls this the
  // significant hole in the axe coverage: staff cards, alumni cards and the
  // gallery figure/figcaption have never been through axe, because real tier-2
  // data cannot exist in CI — which is the entire point of the tier split.
  //
  // These are not real people. They are invented for this suite, exactly as the
  // coach and member accounts in the auth specs are, so nothing here is tier-2
  // data in the sense the privacy guarantee means.
  const staff = [
    { name: 'Fixture Coach', role: 'Head coach', email: 'coach@example.invalid', ordinal: 1, published: true },
    { name: 'Fixture Mentor', role: 'Mentor', email: 'mentor@example.invalid', ordinal: 2, published: true },
    {
      name: STAFF_WITH_PHOTO,
      role: 'Assistant coach',
      email: 'assistant@example.invalid',
      asset_key: STAFF_PHOTO_KEY,
      ordinal: 3,
      published: true,
    },
    { name: STAFF_KEEPS_PHOTO_UNSCRIPTED, role: 'Mentor', email: 'keeper1@example.invalid', ordinal: 4, published: true },
    { name: STAFF_KEEPS_PHOTO_SCRIPTED, role: 'Mentor', email: 'keeper2@example.invalid', ordinal: 5, published: true },
    {
      name: STAFF_WITH_PORTRAIT,
      role: 'Mentor, business',
      email: 'portrait@example.invalid',
      asset_key: STAFF_PORTRAIT_KEY,
      ordinal: 6,
      published: true,
    },
  ];
  const alumni = [
    { name: 'Fixture Graduate', grad_year: 2020, team_role: 'Driver', note: 'Studying engineering.', asset_key: '', published: true },
    { name: 'Second Graduate', grad_year: 2019, team_role: 'Programmer', note: 'Now a mentor.', asset_key: '', published: true },
    // UNPUBLISHED, with a photo key nothing provides: the dashboard's
    // missing-images list is otherwise always empty in this suite (every
    // content key above resolves by construction), and a list never rendered
    // populated is a list axe has never seen. Unpublished so no public page
    // renders a placeholder for it (assets.spec.ts), and validate_manifest does
    // not check an alumni photo key, so the startup scan stays clean.
    { name: 'Draft Graduate', grad_year: 2018, team_role: 'Builder', note: '', asset_key: MISSING_ALUMNI_PHOTO, published: false },
  ];

  // A gallery album, so figure/figcaption is scanned too.
  const galleryKey = assets.length > 0 ? assets[0].key : '';
  if (galleryKey) {
    alumni.push({
      name: ALUMNUS_WITH_SHARED_PHOTO,
      grad_year: 2017,
      team_role: 'Scout',
      note: '',
      asset_key: galleryKey,
      published: false,
    });
  }
  for (const [name, grad_year] of [
    [ALUMNUS_KEEPS_PHOTO_UNSCRIPTED, 2016],
    [ALUMNUS_KEEPS_PHOTO_SCRIPTED, 2015],
    [ALUMNUS_DESCRIBED_UNSCRIPTED, 2014],
  ] as const) {
    alumni.push({ name, grad_year, team_role: 'Builder', note: '', asset_key: '', published: true });
  }
  const mediaItems = galleryKey
    ? [
        { album: '2025', asset_key: galleryKey, caption: 'A fixture photograph', year: 2025, ordinal: 1 },
      ]
    : [];

  // A one-line SVG asset, not derived from any content asset_key, so
  // assets.spec.ts can assert the CSP/nosniff headers on a real SVG
  // response — the file type that becomes script the moment a browser is
  // allowed to treat it as a document, and the one media_resource.cpp makes
  // inert. Real alt text: an asset with empty alt text is refused at
  // startup, and this asset going through that same startup scan is what
  // proves the fixture itself is well-formed, not just convenient.
  const svgFile = 'img/fixture.svg';
  writeFileSync(
    join(mediaScratch, svgFile),
    '<svg xmlns="http://www.w3.org/2000/svg" width="4" height="4"><rect width="4" height="4"/></svg>',
  );
  assets.push({
    key: 'fixture.svg',
    file: svgFile,
    alt: 'A fixture image used only to test that media responses carry the CSP and nosniff headers.',
    width: 4,
    height: 4,
  });

  writeFileSync(join(mediaScratch, 'img/fixture-staff-photo.png'), pixel);
  assets.push({
    key: STAFF_PHOTO_KEY,
    file: 'img/fixture-staff-photo.png',
    alt: 'A fixture photograph of an assistant coach',
    width: 1,
    height: 1,
  });

  // A 2x5 PNG: taller than the 4:5 frame it is shown in.
  writeFileSync(
    join(mediaScratch, 'img/fixture-staff-portrait.png'),
    Buffer.from('iVBORw0KGgoAAAANSUhEUgAAAAIAAAAFCAIAAADg0arLAAAAEElEQVR4nGNoSDgARAx4KAAaEhBBYmj1UwAAAABJRU5ErkJggg==', 'base64'),
  );
  assets.push({
    key: STAFF_PORTRAIT_KEY,
    file: 'img/fixture-staff-portrait.png',
    alt: 'A fixture photograph of a mentor',
    width: 2,
    height: 5,
  });

  writeFileSync(join(mediaScratch, UNLISTED_PHOTO), pixel);
  writeFileSync(join(mediaScratch, UNLISTED_NOT_IMAGE), Buffer.from([0, 0, 0, 1, 0x42, 0x75, 0x64, 0x31]));

  writeFileSync(
    join(mediaScratch, 'manifest.json'),
    JSON.stringify({ assets, media_items: mediaItems, alumni, staff }, null, 2),
  );

  publishDirectory(mediaScratch, mediaDir);

  console.log(`e2e: provisioned ${assets.length} fixture assets`);

  // Build a content copy in which /contact, /schedule and /alumni are
  // published.
  //
  // /contact ships published:false, but a spec that skips itself is a spec
  // that never runs — and the abuse controls and focus management are exactly
  // the parts that break silently. /schedule and /alumni ship published:false
  // too, and are the significant hole in the axe sweep: their renderers have
  // never been scanned populated, because real tier-2 data cannot exist in
  // CI. The committed fixtures are untouched; only the test server sees this
  // copy.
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

  // Events, so the schedule's <time datetime> and its h3/h4 season nesting are
  // scanned. content/events.json ships empty because the live site had no
  // future events to transcribe.
  //
  // Field names and types must match src/content/seed_loader.cpp exactly: the
  // loader reads title/starts_at/ends_at/location/description/season/kind, not
  // name/starts_on/ends_on/note, and season is a JSON number, not a string —
  // get_int() on a string value comes back 0, which would silently collapse
  // both fixture events into the same "0 Season" group instead of "2026".
  // starts_at/ends_at parse with Wt::WDateTime::fromString(text,
  // "yyyy-MM-ddTHH:mm"), so the fixture times are spelled that way too.
  const eventsPath = join(contentScratch, 'events.json');
  writeFileSync(
    eventsPath,
    JSON.stringify(
      {
        events: [
          {
            title: 'Fixture Regional',
            location: 'Fixture High School',
            starts_at: '2026-03-14T09:00',
            ends_at: '2026-03-16T17:00',
            season: 2026,
            description: 'A fixture event, so the schedule renders populated.',
          },
          {
            title: 'Fixture Championship',
            location: 'Fixture Dome',
            starts_at: '2026-04-22T09:00',
            ends_at: '2026-04-25T17:00',
            season: 2026,
            description: '',
          },
        ],
      },
      null,
      2,
    ),
  );

  // Published in the TEST copy only, so axe finally sees the renderers they are
  // built from. docs/known-issues.md prescribes exactly this — "add the two
  // pages to the sweep via a published test-content copy, the pattern already
  // used for /contact" — and says to do it before publishing /alumni for real.
  // The committed fixtures are untouched.
  for (const slug of ['schedule', 'alumni']) {
    const page = pages.pages.find((p: { slug: string }) => p.slug === slug);
    if (!page) {
      throw new Error(`e2e: no /${slug} page in content/pages.json — the a11y sweep cannot cover it`);
    }
    page.published = true;
  }

  // A page that stays dark, so routes.spec.ts's unpublished gate still tests
  // something. Without it that loop would be empty and would pass by having
  // nothing to check — which is worse than not having the test. Publishing
  // /schedule and /alumni above emptied that loop of its previous two members.
  pages.pages.push({
    slug: 'e2e-draft-gate',
    title: 'Draft Gate',
    nav_label: 'Draft Gate',
    nav_order: 99,
    published: false,
    meta_description: '',
    sections: [],
  });

  writeFileSync(pagesPath, JSON.stringify(pages, null, 2));

  publishDirectory(contentScratch, contentDst);

  // The server's wt_config.xml: the committed template with Google's three
  // settings added, so Google is ON for the suite (spec 2026-12-08-google-
  // sign-in). The endpoints themselves point at e2e/fake-google.ts through
  // NORTHTOWN_E2E_GOOGLE_BASE (playwright.config.ts's webServer env); the
  // client id and secret are the fake's, and the redirect endpoint is the
  // e2e server's own /oauth2callback. Written beside .content and .media,
  // outside the test directory the webServer command empties.
  const template = readFileSync(join(__dirname, '..', 'wt_config.template.xml'), 'utf8');
  const anchor = '      <property name="resourcesURL">wt-resources/</property>';
  if (!template.includes(anchor)) {
    throw new Error('wt_config.template.xml no longer holds the resourcesURL property global-setup adds after');
  }
  // Written aside and renamed into place, as the directories above are
  // published: a reader never sees a half-written file.
  const configScratch = `${e2eWtConfigFile}.tmp-${process.pid}-${Date.now()}`;
  writeFileSync(
    configScratch,
    template.replace(
      anchor,
      [
        anchor,
        '      <property name="google-oauth2-client-id">e2e-client</property>',
        '      <property name="google-oauth2-client-secret">e2e-secret</property>',
        `      <property name="google-oauth2-redirect-endpoint">${e2eGoogleRedirectEndpoint}</property>`,
      ].join('\n'),
    ),
  );
  renameSync(configScratch, e2eWtConfigFile);

  console.log('e2e: published /contact, /schedule and /alumni in the test content copy, with fixture events');
}
