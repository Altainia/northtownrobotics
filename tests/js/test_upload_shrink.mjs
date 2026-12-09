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
const createImageBitmap = (file) =>
  decoded ? Promise.resolve({ ...decoded, close() {} }) : Promise.reject(new Error('cannot decode ' + file.name));
vm.runInNewContext(source, { window, document, createImageBitmap, Blob, File, Promise, Math, Array });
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

const file = (name, type, size) => new File([new Uint8Array(size)], name, { type, lastModified: 1234 });

// shrinkFile: a large photo is drawn at the target size and re-encoded, under
// its own name and type.
{
  decoded = { width: 4032, height: 3024 };
  drawn = null;
  encodedSize = 700 * 1024;
  encodedType = null;
  const photo = file('IMG_0001.jpg', 'image/jpeg', 6 * mb);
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
  const photo = file('small.jpg', 'image/jpeg', 2 * mb);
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
  const photo = file('IMG_0002.jpg', 'image/jpeg', 6 * mb);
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
  const photo = file('dense.jpg', 'image/jpeg', 6 * mb);
  assert.equal(await s.shrinkFile(photo), photo);
  encodedSize = mb;
  encodedType = 'image/png';
  const webp = file('photo.webp', 'image/webp', 6 * mb);
  assert.equal(await s.shrinkFile(webp), webp);
  count += 2;
}

console.log(`upload_shrink: ${count} assertions passed`);
