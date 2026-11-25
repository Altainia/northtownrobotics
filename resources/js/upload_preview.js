// The browser half of the upload form's preview (src/admin/upload_form.hpp):
// the file a person has just chosen, drawn from the local file with an object
// URL. Nothing is sent anywhere; the upload still happens only on Upload.
//
// bind(groupId, previewId) listens on the container that wraps the file
// control, not on the <input>: WFileUpload's Ajax upgrade replaces its own
// element and rewrites the input's id, so a listener on the input would be
// lost. `change` bubbles, so one delegated listener survives the swap.
//
// The preview container is a polite live region and starts empty. The
// "can't be previewed" sentence is server-rendered into a hidden element,
// <previewId>-fallback, and copied from there when the browser cannot decode
// the file, so no copy lives in this file.
//
// The object URL is revoked when the file changes and, by a MutationObserver
// that runs only while a URL is held, when the preview leaves the document.
(function () {
  function bind(groupId, previewId) {
    var group = document.getElementById(groupId);
    if (!group || group.ntrPreviewBound) return;
    group.ntrPreviewBound = true;

    var url = null;
    var observer = null;

    function release() {
      if (url) URL.revokeObjectURL(url);
      url = null;
      if (observer) observer.disconnect();
      observer = null;
    }

    function clear(preview) {
      release();
      while (preview.firstChild) preview.removeChild(preview.firstChild);
    }

    function fallback(preview) {
      var source = document.getElementById(previewId + '-fallback');
      clear(preview);
      var sentence = document.createElement('p');
      sentence.className = 'upload-preview-fallback';
      sentence.textContent = source ? source.textContent : '';
      preview.appendChild(sentence);
    }

    group.addEventListener('change', function (event) {
      var input = event.target;
      if (!input || input.type !== 'file') return;
      var preview = document.getElementById(previewId);
      if (!preview) return;

      clear(preview);
      var file = input.files && input.files[0];
      if (!file) return;

      url = URL.createObjectURL(file);
      var item = document.createElement('div');
      item.className = 'upload-preview-item';
      var image = document.createElement('img');
      image.alt = '';
      image.addEventListener('error', function () {
        if (image.parentNode === item) fallback(preview);
      });
      image.src = url;
      var name = document.createElement('span');
      name.className = 'upload-preview-name';
      name.textContent = file.name;
      item.appendChild(image);
      item.appendChild(name);
      preview.appendChild(item);

      observer = new MutationObserver(function () {
        if (!preview.isConnected) release();
      });
      observer.observe(document.body, { childList: true, subtree: true });
    });
  }

  window.ntrUploadPreview = { bind: bind };
})();
