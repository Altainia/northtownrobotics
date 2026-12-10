import { readFileSync } from 'node:fs';
import { fileURLToPath } from 'node:url';
import { dirname, resolve } from 'node:path';
import vm from 'node:vm';
import assert from 'node:assert/strict';

// resources/js/upload_shrink.js: a photo is made smaller in the browser before
// it is sent (the server still checks and shrinks whatever arrives: it is the
// boundary). Its pure part, window.ntrUploadShrink, decides which files are
// worth decoding and the size a decoded one is drawn at; shrinkFile() is run
// here with a stand-in createImageBitmap and canvas, so what is sent for each
// case is checked without a browser.
const here = dirname(fileURLToPath(import.meta.url));
const source = readFileSync(resolve(here, '../../resources/js/upload_shrink.js'), 'utf8');

// What the stand-in canvas was asked to draw, and what its decoder does.
let decoded = null; // {width, height} the next createImageBitmap answers, or null to refuse
let drawn = null;
let encodedSize = 1000; // bytes the next toBlob answers
let encodedType = null; // the type toBlob answers; null: the type asked for
const window = {};
const document = {
  addEventListener() {},
  getElementById() { return null; },
  createElement(tag) {
    assert.equal(tag, 'canvas');
    const canvas = {
      width: 0,
      height: 0,
      getContext() {
        return {
          drawImage(_bitmap, x, y, w, h) { drawn = { x, y, width: w, height: h }; },
        };
      },
      toBlob(callback, type) {
        callback(new Blob([new Uint8Array(encodedSize)], { type: encodedType ?? type }));
      },
    };
    return canvas;
  },
};
// Hooks: every decode is counted, and may be made slow to watch for two at once.
let createImageBitmapCalls = () => {};
let slowDecode = null;
const createImageBitmap = async (file) => {
  createImageBitmapCalls();
  if (slowDecode) await slowDecode();
  if (!decoded) throw new Error('cannot decode ' + file.name);
  return { ...decoded, close() {} };
};
vm.runInNewContext(source, { window, document, createImageBitmap, Blob, File, Promise, Math, Array, Uint8Array, Number, setTimeout, clearTimeout });
const s = window.ntrUploadShrink;
assert.ok(s, 'upload_shrink.js defines window.ntrUploadShrink');

let count = 0;
const mb = 1024 * 1024;
const plain = (o) => (o ? { width: o.width, height: o.height } : o);

// targetSize: the long side to 2400, the other in proportion; never larger.
assert.equal(s.longSide, 2400);
assert.deepEqual(plain(s.targetSize(4000, 3000)), { width: 2400, height: 1800 });
assert.deepEqual(plain(s.targetSize(3000, 4000)), { width: 1800, height: 2400 });
assert.deepEqual(plain(s.targetSize(6000, 1000)), { width: 2400, height: 400 });
// Already within: nothing to do (no upscale, no re-encode).
assert.equal(s.targetSize(2400, 1600), null);
assert.equal(s.targetSize(1200, 800), null);
// A sliver keeps at least one pixel.
assert.deepEqual(plain(s.targetSize(10000, 1)), { width: 2400, height: 1 });
// Nonsense, or more pixels than the server would accept: left to the server.
assert.equal(s.targetSize(0, 100), null);
assert.equal(s.targetSize(NaN, 100), null);
assert.equal(s.targetSize(20000, 20000), null);
count += 10;

// worthDecoding: a JPEG, PNG or WebP over 1 MB, and no larger than the
// server could receive. SVG, HEIC and anything else are sent as they are.
assert.equal(s.worthDecoding('image/jpeg', 5 * mb), true);
assert.equal(s.worthDecoding('image/png', 2 * mb), true);
assert.equal(s.worthDecoding('image/webp', 2 * mb), true);
assert.equal(s.worthDecoding('image/jpeg', 900 * 1024), false);
assert.equal(s.worthDecoding('image/svg+xml', 5 * mb), false);
assert.equal(s.worthDecoding('image/heic', 5 * mb), false);
assert.equal(s.worthDecoding('application/pdf', 5 * mb), false);
assert.equal(s.worthDecoding('', 5 * mb), false);
assert.equal(s.worthDecoding('image/jpeg', 41 * mb), false);
count += 9;

// keepShrunk: only a smaller file of the same type.
const original = { type: 'image/jpeg', size: 5 * mb };
assert.equal(s.keepShrunk(original, { type: 'image/jpeg', size: mb }), true);
assert.equal(s.keepShrunk(original, { type: 'image/jpeg', size: 6 * mb }), false);
// Safari answers a WebP request with a PNG: send the original.
assert.equal(s.keepShrunk({ type: 'image/webp', size: 5 * mb }, { type: 'image/png', size: mb }), false);
assert.equal(s.keepShrunk(original, null), false);
assert.equal(s.keepShrunk(original, { type: 'image/jpeg', size: 0 }), false);
count += 5;

// The first bytes of an image of `width` x `height`, as each format's header
// declares it: what readSize reads, without any pixel data.
const be16 = (v) => [(v >> 8) & 0xff, v & 0xff];
const be32 = (v) => [(v >>> 24) & 0xff, (v >> 16) & 0xff, (v >> 8) & 0xff, v & 0xff];
const le16 = (v) => [v & 0xff, (v >> 8) & 0xff];
const le24 = (v) => [v & 0xff, (v >> 8) & 0xff, (v >> 16) & 0xff];
const ascii = (t) => [...t].map((c) => c.charCodeAt(0));
function jpegHead(width, height, { exifBytes = 0, sof = 0xc0 } = {}) {
  const app1 = exifBytes > 0 ? [0xff, 0xe1, ...be16(exifBytes + 2), ...new Array(exifBytes).fill(0x41)] : [];
  const app0 = [0xff, 0xe0, ...be16(16), ...ascii('JFIF'), 0, 1, 1, 0, 0, 1, 0, 1, 0, 0];
  const dqt = [0xff, 0xdb, ...be16(67), 0, ...new Array(64).fill(1)];
  const sofSeg = [0xff, sof, ...be16(17), 8, ...be16(height), ...be16(width), 3, 1, 0x22, 0, 2, 0x11, 1, 3, 0x11, 1];
  return new Uint8Array([0xff, 0xd8, ...app0, ...app1, ...dqt, ...sofSeg]);
}
function pngHead(width, height) {
  return new Uint8Array([0x89, ...ascii('PNG'), 0x0d, 0x0a, 0x1a, 0x0a, ...be32(13), ...ascii('IHDR'),
    ...be32(width), ...be32(height), 8, 2, 0, 0, 0, 0, 0, 0, 0]);
}
function webpHead(chunk, width, height) {
  let body;
  if (chunk === 'VP8 ') {
    body = [0, 0, 0, 0x9d, 0x01, 0x2a, ...le16(width), ...le16(height)];
  } else if (chunk === 'VP8L') {
    const w = width - 1;
    const h = height - 1;
    body = [0x2f, w & 0xff, ((w >> 8) & 0x3f) | ((h & 0x3) << 6), (h >> 2) & 0xff, (h >> 10) & 0x0f];
  } else {
    body = [0, 0, 0, 0, ...le24(width - 1), ...le24(height - 1)];
  }
  return new Uint8Array([...ascii('RIFF'), 0, 0, 0, 0, ...ascii('WEBP'), ...ascii(chunk), ...le32(body.length), ...body]);
}
function le32(v) { return [v & 0xff, (v >> 8) & 0xff, (v >> 16) & 0xff, (v >>> 24) & 0xff]; }
const HEADS = { 'image/jpeg': jpegHead, 'image/png': pngHead, 'image/webp': (w, h) => webpHead('VP8X', w, h) };

// A file of `size` bytes whose header declares width x height (zeros when no
// size is given: no header at all).
const file = (name, type, size, dims) => {
  const bytes = new Uint8Array(size);
  if (dims && HEADS[type]) bytes.set(HEADS[type](dims.width, dims.height));
  return new File([bytes], name, { type, lastModified: 1234 });
};

// readSize: the size an image's header declares, read before anything is
// decoded; null when the header cannot be read.
{
  assert.deepEqual(plain(s.readSize(jpegHead(4032, 3024))), { width: 4032, height: 3024 });
  // Past a large EXIF block, and a progressive frame (SOF2).
  assert.deepEqual(plain(s.readSize(jpegHead(6000, 4000, { exifBytes: 30000, sof: 0xc2 }))), { width: 6000, height: 4000 });
  assert.deepEqual(plain(s.readSize(pngHead(3000, 2000))), { width: 3000, height: 2000 });
  assert.deepEqual(plain(s.readSize(webpHead('VP8 ', 4000, 3000))), { width: 4000, height: 3000 });
  assert.deepEqual(plain(s.readSize(webpHead('VP8L', 5000, 3333))), { width: 5000, height: 3333 });
  assert.deepEqual(plain(s.readSize(webpHead('VP8X', 12000, 9000))), { width: 12000, height: 9000 });
  // Nothing readable: no header, a JPEG cut before its frame, a PNG cut short.
  assert.equal(s.readSize(new Uint8Array(4096)), null);
  assert.equal(s.readSize(jpegHead(4000, 3000).slice(0, 40)), null);
  assert.equal(s.readSize(pngHead(4000, 3000).slice(0, 20)), null);
  assert.equal(s.readSize(new Uint8Array(0)), null);
  count += 10;
}

// shrinkFile: a large photo is drawn at the target size and re-encoded, under
// its own name and type.
{
  decoded = { width: 4032, height: 3024 };
  drawn = null;
  encodedSize = 700 * 1024;
  encodedType = null;
  const photo = file('IMG_0001.jpg', 'image/jpeg', 6 * mb, { width: 4032, height: 3024 });
  const sent = await s.shrinkFile(photo);
  assert.notEqual(sent, photo);
  assert.deepEqual(drawn, { x: 0, y: 0, width: 2400, height: 1800 });
  assert.equal(sent.name, 'IMG_0001.jpg');
  assert.equal(sent.type, 'image/jpeg');
  assert.equal(sent.size, 700 * 1024);
  count += 5;
}

// A photo already within 2400 px is sent as it is, never re-encoded.
{
  decoded = { width: 2000, height: 1500 };
  drawn = null;
  const photo = file('small.jpg', 'image/jpeg', 2 * mb, { width: 2000, height: 1500 });
  assert.equal(await s.shrinkFile(photo), photo);
  assert.equal(drawn, null);
  count += 2;
}

// A small file is not even decoded.
{
  decoded = { width: 4000, height: 3000 };
  drawn = null;
  const photo = file('tiny.png', 'image/png', 200 * 1024);
  assert.equal(await s.shrinkFile(photo), photo);
  assert.equal(drawn, null);
  count += 2;
}

// SVG is the server's to clean, untouched here.
{
  decoded = { width: 4000, height: 3000 };
  drawn = null;
  const drawing = file('logo.svg', 'image/svg+xml', 2 * mb);
  assert.equal(await s.shrinkFile(drawing), drawing);
  assert.equal(drawn, null);
  count += 2;
}

// A file the browser cannot decode (HEIC on most browsers, a damaged file,
// one too large to decode) is sent as it is, for the server to judge.
{
  decoded = null;
  const photo = file('IMG_0002.jpg', 'image/jpeg', 6 * mb, { width: 4000, height: 3000 });
  assert.equal(await s.shrinkFile(photo), photo);
  const heic = file('IMG_0003.heic', 'image/heic', 3 * mb);
  assert.equal(await s.shrinkFile(heic), heic);
  count += 2;
}

// A re-encode that came out larger, or in another type, is thrown away.
{
  decoded = { width: 5000, height: 4000 };
  encodedSize = 7 * mb;
  encodedType = null;
  const photo = file('dense.jpg', 'image/jpeg', 6 * mb, { width: 5000, height: 4000 });
  assert.equal(await s.shrinkFile(photo), photo);
  encodedSize = mb;
  encodedType = 'image/png';
  const webp = file('photo.webp', 'image/webp', 6 * mb, { width: 5000, height: 4000 });
  assert.equal(await s.shrinkFile(webp), webp);
  count += 2;
}

// A header declaring more pixels than the server accepts is never decoded:
// a phone would run out of memory decoding it, and the server refuses it.
{
  let decodes = 0;
  decoded = { width: 20000, height: 20000 };
  const counting = createImageBitmapCalls;
  createImageBitmapCalls = () => { decodes += 1; };
  const huge = file('huge.jpg', 'image/jpeg', 6 * mb, { width: 20000, height: 20000 });
  assert.equal(await s.shrinkFile(huge), huge);
  // No readable header: sent as it is, without decoding.
  const headless = file('headless.jpg', 'image/jpeg', 6 * mb);
  assert.equal(await s.shrinkFile(headless), headless);
  assert.equal(decodes, 0);
  createImageBitmapCalls = counting;
  count += 3;
}

// Several files are made smaller one at a time, never decoded together, and
// come back in the order chosen.
{
  decoded = { width: 4000, height: 3000 };
  encodedSize = 500 * 1024;
  encodedType = null;
  let inFlight = 0;
  let most = 0;
  slowDecode = async () => {
    inFlight += 1;
    most = Math.max(most, inFlight);
    await new Promise((done) => setTimeout(done, 5));
    inFlight -= 1;
  };
  const chosen = ['a.jpg', 'b.jpg', 'c.jpg', 'd.jpg'].map((n) => file(n, 'image/jpeg', 3 * mb, { width: 4000, height: 3000 }));
  const sent = await s.shrinkAll(chosen);
  assert.equal(most, 1);
  assert.equal(sent.map((f) => f.name).join(','), 'a.jpg,b.jpg,c.jpg,d.jpg');
  assert.ok(sent.every((f, i) => f !== chosen[i] && f.size === 500 * 1024));
  slowDecode = null;
  count += 3;
}

// A file whose slice() throws before any promise exists is sent as it is,
// and the files after it are still made smaller: the chain always ends.
{
  decoded = { width: 4000, height: 3000 };
  encodedSize = 500 * 1024;
  encodedType = null;
  const broken = { name: 'broken.jpg', type: 'image/jpeg', size: 3 * mb, slice() { throw new Error('gone'); } };
  const after = file('after.jpg', 'image/jpeg', 3 * mb, { width: 4000, height: 3000 });
  const sent = await s.shrinkAll([broken, after]);
  assert.equal(sent[0], broken);
  assert.notEqual(sent[1], after);
  assert.equal(sent[1].size, 500 * 1024);
  count += 3;
}

// The limits are the server's, read from the group's data-shrink-*
// attributes (ui::shrink_before_upload); a missing or unreadable one is the
// default, which is the same constant.
{
  const group = (attrs) => ({ getAttribute: (name) => (name in attrs ? attrs[name] : null) });
  assert.deepEqual({ ...s.limitsOf(group({})) }, { ...s.defaults });
  const read = s.limitsOf(group({ 'data-shrink-long-side': '1200', 'data-shrink-max-bytes': '2097152', 'data-shrink-max-pixels': 'x' }));
  assert.equal(read.longSide, 1200);
  assert.equal(read.maxBytes, 2 * mb);
  assert.equal(read.maxPixels, s.defaults.maxPixels);
  // And they decide: the long side the group says, the size it receives.
  assert.deepEqual(plain(s.targetSize(4000, 3000, read)), { width: 1200, height: 900 });
  assert.equal(s.worthDecoding('image/jpeg', 3 * mb, read), false);
  count += 6;
}

// A held press waits at most a minute: within() says whether the shrink
// finished in time, true for one that failed too, false once time ran out.
{
  assert.equal(s.holdMs, 60000);
  assert.equal(await s.within(Promise.resolve(), 50), true);
  assert.equal(await s.within(Promise.reject(new Error('no')), 50), true);
  assert.equal(await s.within(new Promise(() => {}), 10), false);
  count += 4;
}

// The end of a held press's wait: a minute out abandons the work it waited
// for, unless the files were chosen again meanwhile (a new token), whose own
// work goes on; either way the press is not held again for that work.
{
  const pending = Promise.resolve();
  const token = {};
  let group = { ntrShrinkToken: token, ntrShrinkPending: pending };
  s.release(group, token, pending, false);
  assert.notEqual(group.ntrShrinkToken, token);
  assert.equal(group.ntrShrinkPending, null);

  const again = {};
  const newer = Promise.resolve();
  group = { ntrShrinkToken: again, ntrShrinkPending: newer };
  s.release(group, token, pending, false);
  assert.equal(group.ntrShrinkToken, again);
  assert.equal(group.ntrShrinkPending, newer);

  group = { ntrShrinkToken: token, ntrShrinkPending: pending };
  s.release(group, token, pending, true);
  assert.equal(group.ntrShrinkToken, token);
  assert.equal(group.ntrShrinkPending, null);
  count += 6;
}

console.log(`upload_shrink: ${count} assertions passed`);
