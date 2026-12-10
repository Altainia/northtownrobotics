// The browser half of ui::md_editor (src/widgets/md_editor.hpp): a Markdown
// field's toolbar, its shortcuts, its Write / Preview tabs, and the link popup
// (#link-dialog, built by site_shell on every page).
//
// Everything is delegated from the document by data-* attributes, so an editor
// built after this script loaded (a comment's edit form, a page section added)
// needs nothing of its own, and nothing here is a Wt JSlot (CLAUDE.md).
//
// EVERY PRESS IS TYPING. The text transforms below (window.ntrMd, pure, tested
// by tests/js/test_md_editor.mjs) say what the field should hold; apply() then
// replaces only the part that changes through the browser's own editing,
// execCommand('insertText'), so Ctrl+Z undoes it and form_dirty.js and
// dialog.js see an input like any other. Where that command is missing or does
// nothing, setRangeText and an input event stand in (no undo there, but the
// form still knows).
//
// The keys: Ctrl+B, Ctrl+I and Ctrl+K (or Cmd) only while the field has the
// focus, and nothing else in the field is taken, so another script (the @name
// suggestions) can listen to the same box. The arrow keys, Home and End move
// within the toolbar, which is one Tab stop.
//
// The preview is the server's, never drawn here: Preview calls the editor's
// entry in window.ntrMdPreview (a JSignal's call, defined by md_editor.cpp),
// and the server answers with the rendering and ntrMd.previewed(id).
(function () {
  // ── The text transforms: {value, start, end} in, the same out ──

  function lineStartOf(value, at) {
    return value.lastIndexOf('\n', at - 1) + 1;
  }

  function lineEndOf(value, at) {
    var end = value.indexOf('\n', at);
    return end === -1 ? value.length : end;
  }

  // Around the selection, which stays selected inside the markers; with
  // nothing selected, both markers and the cursor between them.
  function wrap(state, marker) {
    var value = state.value;
    var selected = value.slice(state.start, state.end);
    return {
      value: value.slice(0, state.start) + marker + selected + marker + value.slice(state.end),
      start: state.start + marker.length,
      end: state.end + marker.length,
    };
  }

  var NUMBERED = /^\d+\. /;

  // `prefix` at the start of every line the selection touches; taken off
  // them all instead when every one already has it. A selection that ends at
  // the very start of a line leaves that line alone, and a blank line inside
  // a selection of several is neither marked nor counted. '1. ' numbers the
  // lines it adds to, and any number counts as having it.
  function toggleLinePrefix(state, prefix) {
    var value = state.value;
    var numbered = prefix === '1. ';
    var from = lineStartOf(value, state.start);
    var lastAt = state.end > state.start && state.end > from && value.charAt(state.end - 1) === '\n' ? state.end - 1 : state.end;
    var to = lineEndOf(value, lastAt);
    var lines = value.slice(from, to).split('\n');
    var several = lines.length > 1;
    function counts(line) {
      return !several || line.trim() !== '';
    }
    function has(line) {
      return numbered ? NUMBERED.test(line) : line.indexOf(prefix) === 0;
    }
    var all = lines.every(function (line) {
      return !counts(line) || has(line);
    });
    var n = 0;
    var changed = lines.map(function (line) {
      if (!counts(line)) return line;
      if (all) return line.replace(numbered ? NUMBERED : prefix, function () {
        return '';
      });
      if (has(line) && !numbered) return line;
      n += 1;
      var marker = numbered ? n + '. ' : prefix;
      return marker + (numbered ? line.replace(NUMBERED, '') : line);
    });
    var block = changed.join('\n');
    var result = value.slice(0, from) + block + value.slice(to);
    if (state.start === state.end) {
      // The cursor moves with its own line's text.
      var delta = changed[0].length - lines[0].length;
      var at = Math.max(from, state.start + delta);
      return { value: result, start: at, end: at };
    }
    return { value: result, start: from, end: from + block.length };
  }

  // [text](address) over the selection or at the cursor, the cursor after
  // it. Empty text is the address. Brackets in the text are escaped so they
  // cannot end the link early; an address with a space, a parenthesis or an
  // angle bracket is written in angle brackets.
  function insertLink(state, text, address) {
    var words = (text || '').trim() === '' ? address : text;
    words = words.replace(/\\/g, '\\\\').replace(/\[/g, '\\[').replace(/\]/g, '\\]');
    var target = address;
    if (/[\s()<>]/.test(target)) target = '<' + target.replace(/</g, '%3C').replace(/>/g, '%3E') + '>';
    var link = '[' + words + '](' + target + ')';
    var value = state.value.slice(0, state.start) + link + state.value.slice(state.end);
    var at = state.start + link.length;
    return { value: value, start: at, end: at };
  }

  // A web address, an email, or a page on this site: https://…, http://…,
  // mailto:…, or a path starting with one '/'. This helps the person; the
  // server's renderer is the security boundary.
  function validAddress(address) {
    var a = (address || '').trim();
    if (/[\u0000-\u001f\u007f]/.test(a)) return false;
    if (/^https?:\/\/[^\s/?#]+/i.test(a)) return true;
    if (/^mailto:\S+/i.test(a)) return true;
    return /^\/(?![\/\\])/.test(a);
  }

  // ── The field ──

  // Replaces only what differs between the field's text and `next`, through
  // the browser's editing, then selects as `next` says.
  function apply(field, next) {
    var old = field.value;
    var value = next.value;
    var head = 0;
    var max = Math.min(old.length, value.length);
    while (head < max && old.charCodeAt(head) === value.charCodeAt(head)) head += 1;
    var tail = 0;
    while (
      tail < max - head &&
      old.charCodeAt(old.length - 1 - tail) === value.charCodeAt(value.length - 1 - tail)
    ) {
      tail += 1;
    }
    var insert = value.slice(head, value.length - tail);
    field.focus();
    field.setSelectionRange(head, old.length - tail);
    var done = false;
    try {
      done =
        insert === ''
          ? head === old.length - tail || document.execCommand('delete', false)
          : document.execCommand('insertText', false, insert);
    } catch (unsupported) {
      done = false;
    }
    if (!done || field.value !== value) {
      field.setRangeText(value, 0, field.value.length, 'end');
      field.dispatchEvent(new Event('input', { bubbles: true }));
    }
    field.setSelectionRange(next.start, next.end);
  }

  function stateOf(field) {
    return { value: field.value, start: field.selectionStart, end: field.selectionEnd };
  }

  function editorOf(element) {
    return element && element.closest ? element.closest('[data-md-editor]') : null;
  }

  function fieldOf(editor) {
    var field = editor ? document.getElementById(editor.getAttribute('data-md-field')) : null;
    return field && field.tagName === 'TEXTAREA' ? field : null;
  }

  var PREFIXES = { heading: '### ', bullets: '- ', numbers: '1. ', quote: '> ' };
  // Italic is `*`, never `_`: an underscore inside a word is not emphasis
  // (CommonMark's rule), so italic over part of a word would stay as typed.
  var MARKERS = { bold: '**', italic: '*', code: '`' };

  function act(field, action) {
    if (field.disabled || field.readOnly) return;
    if (action === 'link') {
      openLink(field);
      return;
    }
    var state = stateOf(field);
    if (MARKERS[action]) apply(field, wrap(state, MARKERS[action]));
    else if (PREFIXES[action]) apply(field, toggleLinePrefix(state, PREFIXES[action]));
  }

  // ── The link popup ──

  var LINK = { dialog: 'link-dialog', text: 'link-text', address: 'link-address', error: 'link-address-error' };
  var linking = null;

  function byId(id) {
    return document.getElementById(id);
  }

  function setError(message) {
    var error = byId(LINK.error);
    var address = byId(LINK.address);
    if (error) error.textContent = message;
    if (address) address.setAttribute('aria-invalid', message ? 'true' : 'false');
  }

  // Closed without inserting (Escape, Close, a click outside): the focus
  // goes back to the field the popup was opened from. The browser's own
  // return is to whatever held the focus at the open, which is the toolbar's
  // Link button when that was pressed. An insert clears `linking` first and
  // names the field in its own close.
  //
  // The `close` event comes a task after the close itself, by which time the
  // focus may have moved on (a click or a script, in another field): it is
  // taken back only from where the close left it (the opener, or nowhere),
  // never from a control the person has gone to since, which would send what
  // they type next into the field the popup was opened from.
  function watchLinkClose(dialog) {
    if (dialog.ntrMdWatched) return;
    dialog.ntrMdWatched = true;
    dialog.addEventListener('close', function (event) {
      if (event.target !== dialog || !linking) return;
      var field = linking.field;
      var opener = linking.opener;
      linking = null;
      if (!document.contains(field)) return;
      var now = document.activeElement;
      if (now && now !== document.body && now !== opener && now !== field && !dialog.contains(now)) return;
      var focus = function () {
        field.focus();
      };
      if (window.ntrFieldValue && window.ntrFieldValue.quietly) window.ntrFieldValue.quietly(focus);
      else focus();
    });
  }

  function openLink(field) {
    var dialog = byId(LINK.dialog);
    var text = byId(LINK.text);
    var address = byId(LINK.address);
    if (!dialog || !text || !address || !window.ntrDialog) return;
    linking = {
      field: field,
      start: field.selectionStart,
      end: field.selectionEnd,
      opener: document.activeElement,
    };
    watchLinkClose(dialog);
    text.value = field.value.slice(linking.start, linking.end);
    address.value = '';
    setError('');
    window.ntrDialog.open(LINK.dialog, null);
    (text.value === '' ? text : address).focus();
  }

  var REFUSED = 'Enter a web address (https://…), an email (mailto:…) or a page on this site (/…).';

  function insertFromPopup() {
    var text = byId(LINK.text);
    var address = byId(LINK.address);
    if (!linking || !text || !address) return;
    if (!validAddress(address.value)) {
      setError(REFUSED);
      address.focus();
      return;
    }
    var at = linking;
    linking = null;
    var next = insertLink(
      { value: at.field.value, start: at.start, end: at.end },
      text.value.trim(),
      address.value.trim(),
    );
    text.value = '';
    address.value = '';
    setError('');
    // A server-style close: it never asks, the typing having been used.
    window.ntrDialog.close(LINK.dialog, at.field.id);
    apply(at.field, next);
  }

  document.addEventListener('click', function (event) {
    var target = event.target;
    if (!target || !target.closest) return;

    var insert = target.closest('[data-link-action="insert"]');
    if (insert) {
      event.preventDefault();
      insertFromPopup();
      return;
    }

    var button = target.closest('[data-md-action]');
    if (button) {
      var field = fieldOf(editorOf(button));
      if (!field) return;
      event.preventDefault();
      act(field, button.getAttribute('data-md-action'));
      return;
    }

    var tab = target.closest('[data-md-tab]');
    if (tab) {
      event.preventDefault();
      select(editorOf(tab), tab.getAttribute('data-md-tab'));
    }
  });

  // ── Write / Preview ──

  // Asks the server for the preview, marking the panel busy until
  // ntrMd.previewed. Before the Ajax upgrade the editor has no entry in
  // ntrMdPreview yet (the first, plain-HTML render runs no script), so
  // nothing is asked and nothing is marked, or the panel would stay busy for
  // an answer never coming; the entry's arrival calls ntrMd.ready, which asks
  // then.
  function askForPreview(editor, panel) {
    var field = fieldOf(editor);
    var ask = window.ntrMdPreview && window.ntrMdPreview[editor.id];
    if (!field || !ask) return;
    if (panel) {
      panel.setAttribute('data-md-loading', '');
      panel.setAttribute('aria-busy', 'true');
    }
    ask(field.value);
  }

  function select(editor, which) {
    if (!editor) return;
    var preview = which === 'preview';
    var tabs = editor.querySelectorAll('[data-md-tab]');
    for (var i = 0; i < tabs.length; i++) {
      var on = tabs[i].getAttribute('data-md-tab') === which;
      tabs[i].setAttribute('aria-selected', on ? 'true' : 'false');
      tabs[i].setAttribute('tabindex', on ? '0' : '-1');
      tabs[i].classList.toggle('is-selected', on);
    }
    var panel = byId(editor.id.replace(/-editor$/, '') + '-preview');
    if (preview) {
      editor.setAttribute('data-md-mode', 'preview');
      if (panel) panel.setAttribute('data-md-shown', '');
      askForPreview(editor, panel);
    } else {
      editor.removeAttribute('data-md-mode');
      if (panel) panel.removeAttribute('data-md-shown');
    }
  }

  document.addEventListener('keydown', function (event) {
    var target = event.target;
    if (!target || !target.closest) return;

    // Enter in the link popup's fields inserts, as Insert does.
    if (event.key === 'Enter' && (target.id === LINK.text || target.id === LINK.address)) {
      event.preventDefault();
      insertFromPopup();
      return;
    }

    // The shortcuts, in the field only.
    if (target.tagName === 'TEXTAREA' && (event.ctrlKey || event.metaKey) && !event.altKey && !event.shiftKey) {
      var editor = editorOf(target);
      if (editor && fieldOf(editor) === target) {
        var key = (event.key || '').toLowerCase();
        var action = key === 'b' ? 'bold' : key === 'i' ? 'italic' : key === 'k' ? 'link' : null;
        if (action) {
          event.preventDefault();
          act(target, action);
        }
      }
      return;
    }

    // The toolbar's own keys: one Tab stop, the arrows within.
    var button = target.closest('[role="toolbar"] [data-md-action]');
    if (!button) return;
    var buttons = Array.prototype.slice.call(button.closest('[role="toolbar"]').querySelectorAll('[data-md-action]'));
    var at = buttons.indexOf(button);
    var next;
    switch (event.key) {
      case 'ArrowRight': next = (at + 1) % buttons.length; break;
      case 'ArrowLeft': next = (at - 1 + buttons.length) % buttons.length; break;
      case 'Home': next = 0; break;
      case 'End': next = buttons.length - 1; break;
      default: return;
    }
    event.preventDefault();
    for (var i = 0; i < buttons.length; i++) buttons[i].setAttribute('tabindex', i === next ? '0' : '-1');
    buttons[next].focus();
  });

  // A typed address forgets its refusal.
  document.addEventListener('input', function (event) {
    if (event.target && event.target.id === LINK.address) setError('');
  });

  window.ntrMd = {
    wrap: wrap,
    toggleLinePrefix: toggleLinePrefix,
    insertLink: insertLink,
    validAddress: validAddress,
    // What Bold, Italic and Code wrap a selection in.
    markers: MARKERS,
    // Puts `next` ({value, start, end}) in the field as typing would, undoable:
    // mention_suggest.js inserts a chosen name through it.
    apply: apply,
    // The editor's ntrMdPreview entry has just been defined (md_editor.cpp,
    // on its render or the Ajax upgrade): a Preview pressed before it is
    // asked now.
    ready: function (id) {
      var editor = byId(id);
      if (!editor || editor.getAttribute('data-md-mode') !== 'preview') return;
      askForPreview(editor, byId(id.replace(/-editor$/, '') + '-preview'));
    },
    // The server's answer to a Preview: the new rendering is in place.
    previewed: function (id) {
      var editor = byId(id);
      var panel = editor ? byId(id.replace(/-editor$/, '') + '-preview') : null;
      if (!panel) return;
      panel.removeAttribute('data-md-loading');
      panel.setAttribute('aria-busy', 'false');
    },
  };
})();
