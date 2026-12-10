// A photo made smaller in the browser before it is sent: a phone's 5–8 MB
// original takes seconds to send on a home or school connection, and the
// server scales it to 2400 pixels anyway. Bound to every image upload control
// (src/widgets/upload_send.hpp): /admin/media's Add an image, the picker's Add
// tab, the Photos tab and a task attachment. Never to a team document, which
// is stored byte for byte.
//
// A convenience only. The server is the boundary: it checks and shrinks
// whatever arrives exactly as before, so a browser without this script, or one
// that cannot decode a file, sends the original and nothing else changes.
//
// bind(groupId, submitId): the limits are the server's, written on the group
// by ui::shrink_before_upload from its C++ constants (data-shrink-long-side,
// data-shrink-max-bytes, data-shrink-max-pixels; the defaults below only
// stand in for a group without them, and for the pure tests), and the
// progress status it names (data-shrink-status) says "Preparing…" while a
// press waits. On a change of the file control inside groupId
// (delegated, because WFileUpload's Ajax upgrade replaces its own element),
// each chosen JPEG, PNG or WebP over 1 MB is decoded, drawn at 2400 pixels on
// its long side when it is larger, re-encoded in its own type at 85, and the
// control's files replaced with the results (DataTransfer). A press of
// submitId while that work is under way is held and pressed again once it is
// done, so the server's upload() always sends the finished files; after a
// minute (HOLD_MS) the wait is given up and the files are sent as they are.
//
// window.ntrUploadShrink's targetSize, worthDecoding and keepShrunk are pure
// (tests/js/test_upload_shrink.mjs, ctest js_upload_shrink).
(function () {
  // The server's limits, as ui::shrink_before_upload writes them on each
  // group; these defaults are the same constants, for a group without them.
  var DEFAULTS = {
    longSide: 2400, // media::shrink_long_side
    maxBytes: 40 * 1024 * 1024, // media::max_received_bytes
    maxPixels: 100000000, // media::max_pixels: the server refuses more
  };
  var SMALL_BYTES = 1024 * 1024; // under this, sending it costs little: as is
  // How long a held press waits for the shrink before sending as is.
  var HOLD_MS = 60000;
  var QUALITY = 0.85;
  // How much of a file's start is read for its header: past a phone's EXIF
  // block (up to 64 KB) and an ICC profile ahead of a JPEG's frame header.
  var HEAD_BYTES = 256 * 1024;
  var TYPES = ['image/jpeg', 'image/png', 'image/webp'];

  // The size a decoded image is drawn at, or null when it is sent as it is:
  // already within the long side (never scaled up), or not a size at all.
  function targetSize(width, height, limits) {
    var l = limits || DEFAULTS;
    if (!(width > 0) || !(height > 0)) return null;
    if (width * height > l.maxPixels) return null;
    var longest = Math.max(width, height);
    if (longest <= l.longSide) return null;
    var scale = l.longSide / longest;
    return {
      width: Math.max(1, Math.round(width * scale)),
      height: Math.max(1, Math.round(height * scale)),
    };
  }

  // Whether a file is worth decoding at all: a raster photo the server would
  // re-encode, large enough that sending less helps. SVG (the server's
  // cleaner rebuilds it), HEIC and every other type are sent as they are.
  function worthDecoding(type, size, limits) {
    var l = limits || DEFAULTS;
    return TYPES.indexOf(type) >= 0 && size > SMALL_BYTES && size <= l.maxBytes;
  }

  // The limits a group carries (its data-shrink-* attributes), each one it
  // lacks or that does not read as a positive number the default.
  function limitsOf(group) {
    var read = function (name, fallback) {
      var value = group && group.getAttribute ? Number(group.getAttribute(name)) : NaN;
      return value > 0 ? value : fallback;
    };
    return {
      longSide: read('data-shrink-long-side', DEFAULTS.longSide),
      maxBytes: read('data-shrink-max-bytes', DEFAULTS.maxBytes),
      maxPixels: read('data-shrink-max-pixels', DEFAULTS.maxPixels),
    };
  }

  // A promise of whether `promise` settled within `ms`: true when it did
  // (either way), false when the time ran out first.
  function within(promise, ms) {
    return new Promise(function (done) {
      var timer = setTimeout(function () { done(false); }, ms);
      var settled = function () {
        clearTimeout(timer);
        done(true);
      };
      promise.then(settled, settled);
    });
  }

  // The re-encode is sent only when it is smaller and of the same type
  // (Safari answers a WebP request with a PNG).
  function keepShrunk(original, shrunk) {
    return !!shrunk && shrunk.type === original.type && shrunk.size > 0 && shrunk.size < original.size;
  }

  // The size an image's header declares, from its first bytes (a
  // Uint8Array), before anything is decoded: a JPEG's frame header (SOFn), a
  // PNG's IHDR, a WebP's VP8, VP8L or VP8X chunk. null when it cannot be read.
  function readSize(bytes) {
    var n = bytes.length;
    var u16 = function (i) { return (bytes[i] << 8) | bytes[i + 1]; };
    var u32 = function (i) { return ((bytes[i] << 24) >>> 0) + (bytes[i + 1] << 16) + (bytes[i + 2] << 8) + bytes[i + 3]; };
    var le16 = function (i) { return bytes[i] | (bytes[i + 1] << 8); };
    var le24 = function (i) { return bytes[i] | (bytes[i + 1] << 8) | (bytes[i + 2] << 16); };
    var text = function (i, t) {
      if (i + t.length > n) return false;
      for (var k = 0; k < t.length; k += 1) if (bytes[i + k] !== t.charCodeAt(k)) return false;
      return true;
    };
    var size = function (w, h) { return w > 0 && h > 0 ? { width: w, height: h } : null; };

    if (n >= 4 && bytes[0] === 0xff && bytes[1] === 0xd8) {
      var at = 2;
      while (at + 4 <= n) {
        if (bytes[at] !== 0xff) return null;
        var marker = bytes[at + 1];
        if (marker === 0xff) { at += 1; continue; }
        if (marker === 0xd8 || (marker >= 0xd0 && marker <= 0xd7) || marker === 0x01) { at += 2; continue; }
        if (marker === 0xd9 || marker === 0xda) return null; // no frame header before the image data
        var length = u16(at + 2);
        if (length < 2) return null;
        var isFrame = marker >= 0xc0 && marker <= 0xcf && marker !== 0xc4 && marker !== 0xc8 && marker !== 0xcc;
        if (isFrame) {
          if (at + 9 > n) return null;
          return size(u16(at + 7), u16(at + 5));
        }
        at += 2 + length;
      }
      return null;
    }
    if (n >= 24 && bytes[0] === 0x89 && text(1, 'PNG') && text(12, 'IHDR')) {
      return size(u32(16), u32(20));
    }
    if (n >= 16 && text(0, 'RIFF') && text(8, 'WEBP')) {
      if (n >= 30 && text(12, 'VP8 ') && bytes[23] === 0x9d && bytes[24] === 0x01 && bytes[25] === 0x2a) {
        return size(le16(26) & 0x3fff, le16(28) & 0x3fff);
      }
      if (n >= 25 && text(12, 'VP8L') && bytes[20] === 0x2f) {
        var b1 = bytes[21], b2 = bytes[22], b3 = bytes[23], b4 = bytes[24];
        return size(1 + (((b2 & 0x3f) << 8) | b1), 1 + (((b4 & 0x0f) << 10) | (b3 << 2) | ((b2 & 0xc0) >> 6)));
      }
      if (n >= 30 && text(12, 'VP8X')) {
        return size(1 + le24(24), 1 + le24(27));
      }
    }
    return null;
  }

  // A promise of the file to send: the re-encode, or the original whenever
  // anything is not as expected. The header is read first, and a file whose
  // size it does not declare, or that declares more than the server accepts,
  // is never decoded: on a phone, decoding it can end the tab before any
  // fallback runs.
  function shrinkFile(file, limits) {
    var l = limits || DEFAULTS;
    if (!worthDecoding(file.type, file.size, l) || typeof createImageBitmap !== 'function') {
      return Promise.resolve(file);
    }
    return file.slice(0, HEAD_BYTES).arrayBuffer()
      .then(function (head) {
        var declared = readSize(new Uint8Array(head));
        if (!declared || declared.width * declared.height > l.maxPixels || !targetSize(declared.width, declared.height, l)) {
          return null;
        }
        return createImageBitmap(file, { imageOrientation: 'from-image' });
      })
      .then(function (bitmap) {
        if (!bitmap) return file;
        var size = targetSize(bitmap.width, bitmap.height, l);
        if (!size) {
          if (bitmap.close) bitmap.close();
          return file;
        }
        var canvas = document.createElement('canvas');
        canvas.width = size.width;
        canvas.height = size.height;
        var context = canvas.getContext('2d');
        if (!context) return file;
        context.imageSmoothingQuality = 'high';
        context.drawImage(bitmap, 0, 0, size.width, size.height);
        if (bitmap.close) bitmap.close();
        return new Promise(function (done) {
          canvas.toBlob(
            function (blob) {
              done(keepShrunk(file, blob)
                ? new File([blob], file.name, { type: blob.type, lastModified: file.lastModified })
                : file);
            },
            file.type,
            QUALITY
          );
        });
      })
      .catch(function () { return file; });
  }

  // The files to send, made smaller one at a time (one decoded image in
  // memory at once, whatever was chosen), in the order chosen. A file whose
  // work fails in any way, even by throwing before its promise exists (a
  // slice() that throws), is sent as it is, and the rest go on: the chain
  // always ends, so a held press is always pressed again.
  function shrinkAll(files, limits) {
    var sent = [];
    return files.reduce(function (previous, each) {
      return previous.then(function () {
        return Promise.resolve()
          .then(function () { return shrinkFile(each, limits); })
          .catch(function () { return each; })
          .then(function (result) { sent.push(result); });
      });
    }, Promise.resolve()).then(function () { return sent; });
  }

  // What a held press's wait leaves behind on `group`, once it ends:
  // `finished` false (the minute ran out) abandons the work it waited for,
  // so its late result is ignored, but only while `token` is still the
  // group's (a choice made again during the wait is that choice's own work
  // and goes on); and the press is never held again for `pending`.
  function release(group, token, pending, finished) {
    if (!finished && group.ntrShrinkToken === token) group.ntrShrinkToken = {};
    if (group.ntrShrinkPending === pending) group.ntrShrinkPending = null;
  }

  // submit id -> group id, for the held press.
  var holds = {};

  function bind(groupId, submitId) {
    if (submitId) holds[submitId] = groupId;
    var group = document.getElementById(groupId);
    if (!group || group.ntrShrinkBound) return;
    group.ntrShrinkBound = true;

    group.addEventListener('change', function (event) {
      var input = event.target;
      if (!input || input.type !== 'file') return;
      var files = input.files ? Array.prototype.slice.call(input.files) : [];
      var token = {};
      group.ntrShrinkToken = token;
      if (files.length === 0 || typeof DataTransfer !== 'function') {
        group.ntrShrinkPending = null;
        return;
      }
      group.ntrShrinkPending = shrinkAll(files, limitsOf(group)).then(function (sent) {
        // Chosen again meanwhile: that choice's work decides.
        if (group.ntrShrinkToken !== token) return;
        group.ntrShrinkPending = null;
        var changed = sent.some(function (each, i) { return each !== files[i]; });
        if (!changed || !input.isConnected) return;
        try {
          var transfer = new DataTransfer();
          sent.forEach(function (each) { transfer.items.add(each); });
          // Setting files fires no change event, so the preview keeps the
          // originals it drew.
          input.files = transfer.files;
        } catch (ignored) {
          // The originals are sent.
        }
      });
    });
  }

  // Capture phase on the document, ahead of Wt's own listener on the button:
  // a press while the chosen files are still being made smaller waits for
  // them, saying "Preparing…" in the progress status, then presses again; a
  // minute on, it stops waiting and the files are sent as they are (the
  // late result is then ignored, so what was sent stays sent).
  document.addEventListener('click', function (event) {
    var button = event.target && event.target.closest ? event.target.closest('button') : null;
    if (!button || !holds[button.id]) return;
    var group = document.getElementById(holds[button.id]);
    var pending = group && group.ntrShrinkPending;
    if (!pending) return;
    var token = group.ntrShrinkToken;
    event.preventDefault();
    event.stopImmediatePropagation();
    if (button.getAttribute('aria-busy') === 'true') return; // already waiting
    button.setAttribute('aria-busy', 'true');
    var statusId = group.getAttribute('data-shrink-status');
    var status = statusId ? document.getElementById(statusId) : null;
    var before = status ? status.textContent : '';
    if (status) status.textContent = 'Preparing…';
    within(pending, HOLD_MS).then(function (finished) {
      release(group, token, pending, finished);
      // Put back what the server last wrote, so its own "Sending…" is a
      // change it sends.
      if (status && status.textContent === 'Preparing…') status.textContent = before;
      button.removeAttribute('aria-busy');
      if (button.isConnected) button.click();
    });
  }, true);

  window.ntrUploadShrink = {
    longSide: DEFAULTS.longSide,
    defaults: DEFAULTS,
    holdMs: HOLD_MS,
    limitsOf: limitsOf,
    within: within,
    release: release,
    targetSize: targetSize,
    worthDecoding: worthDecoding,
    keepShrunk: keepShrunk,
    readSize: readSize,
    shrinkFile: shrinkFile,
    shrinkAll: shrinkAll,
    bind: bind,
  };
})();
