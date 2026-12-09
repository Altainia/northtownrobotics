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
// bind(groupId, submitId): on a change of the file control inside groupId
// (delegated, because WFileUpload's Ajax upgrade replaces its own element),
// each chosen JPEG, PNG or WebP over 1 MB is decoded, drawn at 2400 pixels on
// its long side when it is larger, re-encoded in its own type at 85, and the
// control's files replaced with the results (DataTransfer). A press of
// submitId while that work is under way is held and pressed again once it is
// done, so the server's upload() always sends the finished files.
//
// window.ntrUploadShrink's targetSize, worthDecoding and keepShrunk are pure
// (tests/js/test_upload_shrink.mjs, ctest js_upload_shrink).
(function () {
  var LONG_SIDE = 2400; // media::shrink_long_side
  var SMALL_BYTES = 1024 * 1024; // under this, sending it costs little: as is
  var MAX_DECODE_BYTES = 40 * 1024 * 1024; // media::max_received_bytes
  var MAX_PIXELS = 100000000; // media::max_pixels: the server refuses more
  var QUALITY = 0.85;
  var TYPES = ['image/jpeg', 'image/png', 'image/webp'];

  // The size a decoded image is drawn at, or null when it is sent as it is:
  // already within the long side (never scaled up), or not a size at all.
  function targetSize(width, height) {
    if (!(width > 0) || !(height > 0)) return null;
    if (width * height > MAX_PIXELS) return null;
    var longest = Math.max(width, height);
    if (longest <= LONG_SIDE) return null;
    var scale = LONG_SIDE / longest;
    return {
      width: Math.max(1, Math.round(width * scale)),
      height: Math.max(1, Math.round(height * scale)),
    };
  }

  // Whether a file is worth decoding at all: a raster photo the server would
  // re-encode, large enough that sending less helps. SVG (the server's
  // cleaner rebuilds it), HEIC and every other type are sent as they are.
  function worthDecoding(type, size) {
    return TYPES.indexOf(type) >= 0 && size > SMALL_BYTES && size <= MAX_DECODE_BYTES;
  }

  // The re-encode is sent only when it is smaller and of the same type
  // (Safari answers a WebP request with a PNG).
  function keepShrunk(original, shrunk) {
    return !!shrunk && shrunk.type === original.type && shrunk.size > 0 && shrunk.size < original.size;
  }

  // A promise of the file to send: the re-encode, or the original whenever
  // anything is not as expected.
  function shrinkFile(file) {
    if (!worthDecoding(file.type, file.size) || typeof createImageBitmap !== 'function') {
      return Promise.resolve(file);
    }
    return createImageBitmap(file, { imageOrientation: 'from-image' })
      .then(function (bitmap) {
        var size = targetSize(bitmap.width, bitmap.height);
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
      group.ntrShrinkPending = Promise.all(files.map(shrinkFile)).then(function (sent) {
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
  // them, then presses again.
  document.addEventListener('click', function (event) {
    var button = event.target && event.target.closest ? event.target.closest('button') : null;
    if (!button || !holds[button.id]) return;
    var group = document.getElementById(holds[button.id]);
    var pending = group && group.ntrShrinkPending;
    if (!pending) return;
    event.preventDefault();
    event.stopImmediatePropagation();
    button.setAttribute('aria-busy', 'true');
    pending.then(function () {
      button.removeAttribute('aria-busy');
      if (button.isConnected) button.click();
    });
  }, true);

  window.ntrUploadShrink = {
    longSide: LONG_SIDE,
    targetSize: targetSize,
    worthDecoding: worthDecoding,
    keepShrunk: keepShrunk,
    shrinkFile: shrinkFile,
    bind: bind,
  };
})();
