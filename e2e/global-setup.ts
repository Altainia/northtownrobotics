import { mkdirSync, rmSync, writeFileSync, readFileSync, existsSync, cpSync, renameSync } from 'node:fs';
import { join, dirname } from 'node:path';
import { deflateSync, crc32 } from 'node:zlib';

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

// A page of galleries in every display (widgets/gallery.hpp), published in
// the test content copy and kept out of the nav (no nav label): a grid and a
// strip of photos of mixed shapes (a phone's tall screenshot, a panorama, a
// landscape, a portrait and a square), and Automatic with 5, 8 and 3 photos,
// either side of its thresholds (a strip above 6 photos on a wide screen and
// above 3 below 48rem), then two strips whose headings are cleared
// (GALLERY_UNNAMED). Real sizes, so the startup fill-in makes each photo's
// 800 px copy and the srcset offers it. Nothing writes to them.
export const GALLERY_PAGE = '/e2e-galleries';
export const GALLERY_PAGE_TITLE = 'Gallery Fixtures';
export const GALLERY_SECTIONS = {
  grid: 'Mixed shapes in a grid',
  strip: 'Mixed shapes in a strip',
  five: 'Five photos, automatic',
  eight: 'Eight photos, automatic',
  three: 'Three photos, automatic',
} as const;
// Two strips of five with their headings cleared, after the sections above
// (wide enough to scroll at 1280): each is named by the page's title and a
// hidden "Photos" / "Photos 2".
export const GALLERY_UNNAMED = [`${GALLERY_PAGE_TITLE} Photos`, `${GALLERY_PAGE_TITLE} Photos 2`] as const;

// A seeded robot given a gallery of five photos (its slug's album), so a
// robot's gallery is swept by a11y.spec.ts and no-sideways-scroll.spec.ts.
// Nothing else edits this robot.
export const ROBOT_GALLERY = '/robots/guido-2015';

// A PNG of `width` by `height`: a diagonal blend from `from` to `to`, inside
// a dark frame a twentieth of its short side thick, so a photo cropped to
// fill its frame visibly loses its edges and one shown whole keeps them.
function framedPng(width: number, height: number, from: number[], to: number[]): Buffer {
  const border = Math.max(2, Math.round(Math.min(width, height) / 20));
  const rows = Buffer.alloc((width * 3 + 1) * height);
  for (let y = 0; y < height; y++) {
    const row = y * (width * 3 + 1);
    rows[row] = 0;
    for (let x = 0; x < width; x++) {
      const at = row + 1 + x * 3;
      const edge = x < border || y < border || x >= width - border || y >= height - border;
      const t = (x / width + y / height) / 2;
      for (let c = 0; c < 3; c++) {
        rows[at + c] = edge ? 30 : Math.round(from[c] + (to[c] - from[c]) * t);
      }
    }
  }
  const chunk = (type: string, data: Buffer) => {
    const length = Buffer.alloc(4);
    length.writeUInt32BE(data.length);
    const body = Buffer.concat([Buffer.from(type, 'latin1'), data]);
    const crc = Buffer.alloc(4);
    crc.writeUInt32BE(crc32(body) >>> 0);
    return Buffer.concat([length, body, crc]);
  };
  const header = Buffer.alloc(13);
  header.writeUInt32BE(width, 0);
  header.writeUInt32BE(height, 4);
  header[8] = 8; // bit depth
  header[9] = 2; // truecolour
  return Buffer.concat([
    Buffer.from([0x89, 0x50, 0x4e, 0x47, 0x0d, 0x0a, 0x1a, 0x0a]),
    chunk('IHDR', header),
    chunk('IDAT', deflateSync(rows)),
    chunk('IEND', Buffer.alloc(0)),
  ]);
}

// The "places" entries for the content fixtures' images: a page section's
// image (`section:<id>`), a robot's main photo (`robot:<id>`) and a sponsor's
// logo (`sponsor:<id>`), each with its image's fixture description. The ids
// are the ones the seed loader gives a fresh database, which inserts every
// page's sections, then the robots, then the sponsors, in file order, each
// table numbered from 1 (src/content/seed_loader.cpp). The suite's own
// pages are appended after content/pages.json's and hold no image section,
// so the committed files alone decide the ids. A gallery's asset_key is an
// album name, never an image. global-setup-hook.ts checks every id against
// the seeded database before any test runs, and fails the run on a mismatch.
function contentPlaces(contentDir: string, altOf: Map<string, string>) {
  const places: { place: string; image: string; alt: string; credit: string; decorative: boolean }[] = [];
  const add = (place: string, image: string | undefined) => {
    const alt = image ? altOf.get(image) : undefined;
    if (image && alt) places.push({ place, image, alt, credit: '', decorative: false });
  };
  const read = <T>(file: string): T | undefined => {
    const path = join(contentDir, file);
    return existsSync(path) ? (JSON.parse(readFileSync(path, 'utf8')) as T) : undefined;
  };
  let section = 0;
  for (const page of read<{ pages: { sections?: { type?: string; asset_key?: string }[] }[] }>('pages.json')?.pages ??
    []) {
    for (const s of page.sections ?? []) {
      section += 1;
      if (s.type !== 'gallery') add(`section:${section}`, s.asset_key);
    }
  }
  (read<{ robots: { hero_asset_key?: string }[] }>('robots.json')?.robots ?? []).forEach((r, i) =>
    add(`robot:${i + 1}`, r.hero_asset_key),
  );
  (read<{ sponsors: { logo_asset_key?: string }[] }>('sponsors.json')?.sponsors ?? []).forEach((sp, i) =>
    add(`sponsor:${i + 1}`, sp.logo_asset_key),
  );
  return places;
}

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
  // people-drag.spec.ts's own, one set per project (it runs in Chromium and
  // in WebKit at the same time): three coaches each, and three alumni each in
  // a year nobody else has. Appended last, so no other test's row index
  // moves, and the alumni already grouped newest year first, so the first
  // alumni write (which groups the array) moves none of them either.
  for (const [prefix, first] of [
    ['E2E Drag Coach', 7],
    ['E2E WebKit Drag Coach', 10],
  ] as const) {
    ['A', 'B', 'C'].forEach((letter, i) =>
      staff.push({ name: `${prefix} ${letter}`, role: 'Mentor', email: '', ordinal: first + i, published: true }),
    );
  }
  for (const [prefix, grad_year] of [
    ['E2E WebKit Drag Graduate', 1991],
    ['E2E Drag Graduate', 1990],
  ] as const) {
    for (const letter of ['A', 'B', 'C']) {
      alumni.push({ name: `${prefix} ${letter}`, grad_year, team_role: 'Builder', note: '', asset_key: '', published: true });
    }
  }
  const mediaItems: { album: string; asset_key: string; caption: string; year: number; ordinal: number }[] = galleryKey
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

  // The gallery page's photos (GALLERY_PAGE above).
  const galleryShapes = [
    { key: 'e2e-gallery.phone', width: 1080, height: 2400, from: [40, 90, 160], to: [120, 200, 230], alt: 'A tall phone screenshot of the pit schedule' },
    { key: 'e2e-gallery.panorama', width: 2400, height: 600, from: [200, 120, 40], to: [240, 210, 120], alt: 'A panorama of the arena from the stands' },
    { key: 'e2e-gallery.landscape', width: 1600, height: 1200, from: [60, 140, 70], to: [170, 220, 140], alt: 'The robot on the practice field' },
    { key: 'e2e-gallery.portrait', width: 1200, height: 1600, from: [150, 60, 120], to: [230, 160, 200], alt: 'A driver at the controls' },
    { key: 'e2e-gallery.square', width: 1000, height: 1000, from: [90, 90, 90], to: [200, 200, 200], alt: 'The team banner' },
    { key: 'e2e-gallery.wide', width: 1800, height: 1000, from: [30, 120, 120], to: [140, 220, 210], alt: 'The pit crew at work' },
    { key: 'e2e-gallery.tall', width: 900, height: 1400, from: [120, 80, 30], to: [220, 180, 110], alt: 'The drive base, from above' },
    { key: 'e2e-gallery.wide-two', width: 1400, height: 1050, from: [70, 60, 150], to: [170, 160, 230], alt: 'Judges at the pit' },
  ];
  for (const shape of galleryShapes) {
    const file = `img/${shape.key.replace(/[^a-z0-9]+/gi, '-')}.png`;
    writeFileSync(join(mediaScratch, file), framedPng(shape.width, shape.height, shape.from, shape.to));
    assets.push({ key: shape.key, file, alt: shape.alt, width: shape.width, height: shape.height });
  }
  const galleryAlbums: Record<string, string[]> = {
    'e2e-mixed': galleryShapes.slice(0, 5).map((s) => s.key),
    'e2e-five': galleryShapes.slice(0, 5).map((s) => s.key),
    'e2e-eight': galleryShapes.map((s) => s.key),
    'e2e-three': galleryShapes.slice(2, 5).map((s) => s.key),
    // A robot's gallery is the album its slug names, Automatic: five photos,
    // a grid on a wide screen and a strip on a phone (ROBOT_GALLERY).
    [ROBOT_GALLERY.slice('/robots/'.length)]: galleryShapes.slice(0, 5).map((s) => s.key),
  };
  for (const [album, keys] of Object.entries(galleryAlbums)) {
    keys.forEach((asset_key, i) =>
      mediaItems.push({ album, asset_key, caption: `Photo ${i + 1} of ${album.replace(/^e2e-/, '')}`, year: 2024, ordinal: i + 1 }),
    );
  }

  writeFileSync(join(mediaScratch, UNLISTED_PHOTO), pixel);
  writeFileSync(join(mediaScratch, UNLISTED_NOT_IMAGE), Buffer.from([0, 0, 0, 1, 0x42, 0x75, 0x64, 0x31]));

  // An image has no words of its own: each place that shows one is
  // described there (alt text per use). Every fixture image's `alt` above is
  // the description each place showing it gets: an album photo, a coach and
  // an alumnus carry it on their own entry, and a page section's image, a
  // robot's main photo and a sponsor's logo a "places" entry.
  const altOf = new Map(assets.map((a) => [a.key, a.alt]));
  const described = <T extends { asset_key?: string }>(entry: T) => {
    const alt = entry.asset_key ? altOf.get(entry.asset_key) : undefined;
    return alt ? { ...entry, alt, credit: '', decorative: false } : entry;
  };
  const manifest = {
    assets: assets.map(({ alt: _alt, ...image }) => image),
    media_items: mediaItems.map(described),
    alumni: alumni.map(described),
    staff: staff.map(described),
    places: contentPlaces(contentDir, altOf),
  };
  writeFileSync(join(mediaScratch, 'manifest.json'), JSON.stringify(manifest, null, 2));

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

  // The gallery page (GALLERY_PAGE), published and out of the nav.
  pages.pages.push({
    slug: GALLERY_PAGE.slice(1),
    title: GALLERY_PAGE_TITLE,
    nav_label: '',
    nav_order: 98,
    published: true,
    meta_description: 'Galleries in every display, for the e2e suite.',
    sections: [
      { type: 'gallery', heading: GALLERY_SECTIONS.grid, body: '', asset_key: 'e2e-mixed', gallery_display: 'grid' },
      { type: 'gallery', heading: GALLERY_SECTIONS.strip, body: '', asset_key: 'e2e-mixed', gallery_display: 'strip' },
      { type: 'gallery', heading: GALLERY_SECTIONS.five, body: '', asset_key: 'e2e-five', gallery_display: 'automatic' },
      { type: 'gallery', heading: GALLERY_SECTIONS.eight, body: '', asset_key: 'e2e-eight' },
      { type: 'gallery', heading: GALLERY_SECTIONS.three, body: '', asset_key: 'e2e-three' },
      { type: 'gallery', heading: '', body: '', asset_key: 'e2e-five', gallery_display: 'strip' },
      { type: 'gallery', heading: '', body: '', asset_key: 'e2e-five', gallery_display: 'strip' },
    ],
  });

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
