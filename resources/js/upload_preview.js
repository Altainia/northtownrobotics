// The browser half of the upload form's preview (src/admin/upload_form.hpp):
// the files a person has just chosen, drawn from the local files with object
// URLs. Nothing is sent anywhere; the upload still happens only on Upload.
//
// bind(groupId, previewId) listens on the container that wraps the file
// control, not on the <input>: WFileUpload's Ajax upgrade replaces its own
// element and rewrites the input's id, so a listener on the input would be
// lost. `change` bubbles, so one delegated listener survives the swap.
//
// Every chosen file gets one .upload-preview-item: its picture and its name.
// A single-file control simply has one. A file the browser cannot decode keeps
// its name and shows the "can't be previewed" sentence in place of a picture;
// that sentence is server-rendered into a hidden element, <previewId>-fallback,
// and copied from there, so no copy lives in this file.
//
// The preview container is a polite live region and starts empty. Choosing
// again replaces the previews; an empty choice clears them. clear(previewId)
// empties it from the server's side (after an upload).
//
// The object URLs are revoked when the files change, when the preview is
// cleared, by a MutationObserver that runs only while URLs are held when the
// preview leaves the document, and when the <dialog> holding it closes (its
// content stays in the DOM).
(function () {
  function bind(groupId, previewId) {
    var group = document.getElementById(groupId);
    if (!group || group.ntrPreviewBound) return;
    group.ntrPreviewBound = true;

    var urls = [];
    var observer = null;

    function release() {
      urls.forEach(function (url) { URL.revokeObjectURL(url); });
      urls = [];
      if (observer) observer.disconnect();
      observer = null;
    }

    function clear(preview) {
      release();
      while (preview.firstChild) preview.removeChild(preview.firstChild);
    }

    function fallbackSentence() {
      var source = document.getElementById(previewId + '-fallback');
      var sentence = document.createElement('p');
      sentence.className = 'upload-preview-fallback';
      sentence.textContent = source ? source.textContent : '';
      return sentence;
    }

    function addItem(preview, file) {
      var url = URL.createObjectURL(file);
      urls.push(url);
      var item = document.createElement('div');
      item.className = 'upload-preview-item';
      var image = document.createElement('img');
      image.alt = '';
      image.addEventListener('error', function () {
        if (!image.isConnected) return;
        item.replaceChild(fallbackSentence(), image);
      });
      image.src = url;
      var name = document.createElement('span');
      name.className = 'upload-preview-name';
      name.textContent = file.name;
      item.appendChild(image);
      item.appendChild(name);
      preview.appendChild(item);
    }

    var preview0 = document.getElementById(previewId);
    if (preview0) {
      preview0.ntrPreviewClear = function () { clear(preview0); };
    }

    group.addEventListener('change', function (event) {
      var input = event.target;
      if (!input || input.type !== 'file') return;
      var preview = document.getElementById(previewId);
      if (!preview) return;

      clear(preview);
      var files = input.files ? Array.prototype.slice.call(input.files) : [];
      if (files.length === 0) return;
      files.forEach(function (file) { addItem(preview, file); });

      // A closed popup keeps its content in the document until the next
      // open, so the preview does not leave it: release on the dialog's close.
      // One listener per dialog, however many times files are chosen.
      var dialog = preview.closest && preview.closest('dialog');
      if (dialog && !dialog.ntrPreviewReleases) {
        dialog.ntrPreviewReleases = true;
        dialog.addEventListener('close', release);
      }

      observer = new MutationObserver(function () {
        if (!preview.isConnected) release();
      });
      observer.observe(document.body, { childList: true, subtree: true });
    });
  }

  // Empties a bound preview and revokes its URLs: the server's call after the
  // chosen files were uploaded.
  function clearPreview(previewId) {
    var preview = document.getElementById(previewId);
    if (preview && preview.ntrPreviewClear) preview.ntrPreviewClear();
  }

  window.ntrUploadPreview = { bind: bind, clear: clearPreview };
})();
