// @mention suggestions: a list of the board's names under the cursor while it
// sits in an "@ word" of a field marked data-mention-roster (the comment box,
// a comment's edit form and the archive reason; src/tasks/comment_thread.cpp
// and archive_form.cpp set it to a JSON array of display names, never
// usernames, less the viewer's own).
//
// A CONVENIENCE, NOT THE AUTHORITY. Choosing a name only types "@Name " into
// the field; what a posted text mentions is tasks::parse_mentions' answer on
// the server against the roster as it stands at the press. The trailing space
// is what keeps a chosen "Alex Smith" from reading as "Alex Smithers" there:
// the parser's longest match must end at a word boundary.
//
// When it opens: the cursor (no selection) is inside an @ word, an '@' at the
// start of the text or after anything but a letter or digit (so
// sam@example.com never counts), running to the next whitespace. The query
// is the part between the '@' and the cursor; choosing replaces the whole
// word, the part after the cursor included. It opens however the cursor got
// there: typing, a click, the arrow keys. Escape closes it until the cursor
// leaves that word.
//
// The keys, only while the list is open: Up and Down move the active name,
// Enter or Tab chooses it, Escape closes the list (and only the list: it is
// prevented in the capture phase on the window, before dialog.js's popup
// Escape, which leaves a handled keypress alone). With the list closed every
// key is the field's (and md_editor.js's shortcuts are untouched): Enter is a
// newline. The insertion goes through md_editor.js's apply()
// (execCommand('insertText')), so Ctrl+Z undoes it and form_dirty.js and
// dialog.js see typing.
//
// Accessibility: the field keeps its own role (a <textarea> may not be a
// combobox: axe's aria-allowed-role, and aria-expanded is not allowed on a
// textbox), and carries the rest of the pattern: aria-autocomplete="list",
// aria-controls naming the list and aria-activedescendant its active option,
// both only while it is open. The list is a ul role=listbox of role=option
// items, built here in the popup the field is in (else the page's <main>), so
// a modal <dialog> neither hides it under the top layer nor makes it inert.
// A polite status says how many names are offered when that changes.
//
// One listener per event, delegated, never a Wt JSlot (CLAUDE.md). The pure
// half, window.ntrMention, is tested by tests/js/test_mention_suggest.mjs.
(function () {
  var MAX = 8;
  var LIST_ID = 'mention-list';
  var STATUS_ID = 'mention-status';
  var LETTER_OR_DIGIT = /[\p{L}\p{N}]/u;
  var SPACE = /\s/;

  // ── The pure half ──

  // The @ word the cursor is in: {start (the '@'), end (the word's end, past
  // the cursor), query (from after the '@' to the cursor)}, or null.
  function atWord(value, cursor) {
    var at = cursor - 1;
    while (at >= 0) {
      var c = value.charAt(at);
      if (c === '@') break;
      if (SPACE.test(c)) return null;
      at -= 1;
    }
    if (at < 0) return null;
    if (at > 0) {
      // The character before the '@', a whole code point.
      var before = value.charAt(at - 1);
      var code = value.charCodeAt(at - 1);
      if (code >= 0xdc00 && code <= 0xdfff && at > 1) before = value.slice(at - 2, at);
      if (LETTER_OR_DIGIT.test(before)) return null;
    }
    var end = cursor;
    while (end < value.length && !SPACE.test(value.charAt(end)) && value.charAt(end) !== '@') end += 1;
    return { start: at, end: end, query: value.slice(at + 1, cursor) };
  }

  function fold(text) {
    return text.toLowerCase();
  }

  // 0: the name starts with the query; 1: another of its words does; -1: no
  // match. A word's leading punctuation is skipped ("(Coach) Rivera").
  function rank(name, query) {
    var folded = fold(name);
    if (folded.indexOf(query) === 0) return 0;
    var words = folded.split(/\s+/);
    for (var i = 1; i < words.length; i++) {
      var word = words[i];
      if (word.indexOf(query) === 0 || word.replace(/^[^\p{L}\p{N}]+/u, '').indexOf(query) === 0) return 1;
    }
    return -1;
  }

  // The names to offer for `query`, best first: a match at the name's start,
  // then the shortest, then alphabetical. At most MAX.
  function matches(names, query) {
    var q = fold(query);
    var found = [];
    for (var i = 0; i < names.length; i++) {
      var r = rank(names[i], q);
      if (r >= 0) found.push({ name: names[i], rank: r });
    }
    found.sort(function (a, b) {
      if (a.rank !== b.rank) return a.rank - b.rank;
      if (a.name.length !== b.name.length) return a.name.length - b.name.length;
      var fa = fold(a.name);
      var fb = fold(b.name);
      if (fa !== fb) return fa < fb ? -1 : 1;
      return a.name < b.name ? -1 : a.name > b.name ? 1 : 0;
    });
    return found.slice(0, MAX).map(function (entry) {
      return entry.name;
    });
  }

  // The field with the whole word replaced by "@Name ", and where the cursor
  // goes: after the space.
  function replace(value, word, name) {
    var inserted = '@' + name + ' ';
    return { value: value.slice(0, word.start) + inserted + value.slice(word.end), cursor: word.start + inserted.length };
  }

  window.ntrMention = { atWord: atWord, matches: matches, replace: replace };

  // ── The field ──

  var open = null; // {field, word, names, active}
  var dismissed = null; // {field, start}: Escape's word, closed until left
  var announced = -1;

  function rosterOf(field) {
    if (!field || field.tagName !== 'TEXTAREA' || !field.hasAttribute('data-mention-roster')) return null;
    if (field.disabled || field.readOnly) return null;
    try {
      var names = JSON.parse(field.getAttribute('data-mention-roster'));
      return Array.isArray(names) ? names.filter(function (n) { return typeof n === 'string'; }) : null;
    } catch (malformed) {
      return null;
    }
  }

  // The popup the field is in, else the page's <main>: where the list must
  // live to be seen and pressed (a modal popup covers and inerts the rest),
  // and inside a landmark (axe's region rule). A direct child of either, so
  // no containment between them (the popup body's container-type) becomes
  // the fixed list's containing block.
  function hostOf(field) {
    return field.closest('dialog') || field.closest('main') || document.body;
  }

  function listFor(field) {
    var list = document.getElementById(LIST_ID);
    if (!list) {
      list = document.createElement('ul');
      list.id = LIST_ID;
      list.className = 'mention-list';
      list.setAttribute('role', 'listbox');
      list.setAttribute('aria-label', 'Names to mention');
      // dialog.js: a press outside the popup while this has items closes
      // this, not the popup.
      list.setAttribute('data-closes-first', '');
      list.hidden = true;
    }
    var status = document.getElementById(STATUS_ID);
    if (!status) {
      status = document.createElement('div');
      status.id = STATUS_ID;
      status.className = 'visually-hidden';
      status.setAttribute('role', 'status');
    }
    var host = hostOf(field);
    if (list.parentNode !== host) host.appendChild(list);
    if (status.parentNode !== host) host.appendChild(status);
    return list;
  }

  function optionId(i) {
    return 'mention-option-' + i;
  }

  function close() {
    var list = document.getElementById(LIST_ID);
    if (list) {
      list.textContent = '';
      list.hidden = true;
    }
    var status = document.getElementById(STATUS_ID);
    if (status) status.textContent = '';
    announced = -1;
    if (open) {
      open.field.removeAttribute('aria-activedescendant');
      open.field.removeAttribute('aria-controls');
    }
    open = null;
  }

  function update(field) {
    var names = rosterOf(field);
    if (!names) return;
    var word = field.selectionStart === field.selectionEnd ? atWord(field.value, field.selectionStart) : null;
    if (!word) {
      dismissed = null;
      close();
      return;
    }
    if (dismissed && (dismissed.field !== field || dismissed.start !== word.start)) dismissed = null;
    if (dismissed) {
      close();
      return;
    }
    var found = matches(names, word.query);
    if (found.length === 0) {
      close();
      return;
    }
    var keep = open && open.field === field ? open.names[open.active] : null;
    var active = keep ? Math.max(0, found.indexOf(keep)) : 0;
    if (open && open.field !== field) close();
    open = { field: field, word: word, names: found, active: active };
    draw();
  }

  function draw() {
    var field = open.field;
    var list = listFor(field);
    list.textContent = '';
    for (var i = 0; i < open.names.length; i++) {
      var item = document.createElement('li');
      item.id = optionId(i);
      item.className = 'mention-option';
      item.setAttribute('role', 'option');
      item.setAttribute('aria-selected', i === open.active ? 'true' : 'false');
      item.setAttribute('data-mention-name', open.names[i]);
      item.textContent = open.names[i];
      list.appendChild(item);
    }
    list.hidden = false;
    field.setAttribute('aria-autocomplete', 'list');
    field.setAttribute('aria-controls', LIST_ID);
    field.setAttribute('aria-activedescendant', optionId(open.active));
    if (announced !== open.names.length) {
      announced = open.names.length;
      var status = document.getElementById(STATUS_ID);
      if (status) {
        status.textContent =
          (announced === 1 ? '1 name' : announced + ' names') + ' to mention. Up and down to choose, Enter to insert.';
      }
    }
    place();
    var active = document.getElementById(optionId(open.active));
    if (active && active.scrollIntoView) active.scrollIntoView({ block: 'nearest' });
  }

  function move(by) {
    open.active = (open.active + by + open.names.length) % open.names.length;
    draw();
  }

  function choose(name) {
    var field = open.field;
    var word = atWord(field.value, field.selectionStart) || open.word;
    var next = replace(field.value, word, name);
    dismissed = null;
    close();
    var md = window.ntrMd;
    if (md && md.apply) {
      md.apply(field, { value: next.value, start: next.cursor, end: next.cursor });
    } else {
      field.focus();
      field.setRangeText(next.value, 0, field.value.length, 'end');
      field.setSelectionRange(next.cursor, next.cursor);
      field.dispatchEvent(new Event('input', { bubbles: true }));
    }
  }

  // ── Where the list goes: under the @, or above it without room ──

  var COPIED = [
    'boxSizing', 'width', 'borderTopWidth', 'borderRightWidth', 'borderBottomWidth', 'borderLeftWidth',
    'paddingTop', 'paddingRight', 'paddingBottom', 'paddingLeft', 'fontStyle', 'fontVariant', 'fontWeight',
    'fontStretch', 'fontSize', 'lineHeight', 'fontFamily', 'textAlign', 'textTransform', 'textIndent',
    'letterSpacing', 'wordSpacing', 'tabSize',
  ];

  // The viewport point of the '@' in the field: a copy of the field's text up
  // to it, laid out the same way off screen.
  function caretPoint(field, index) {
    var style = getComputedStyle(field);
    var mirror = document.createElement('div');
    for (var i = 0; i < COPIED.length; i++) mirror.style[COPIED[i]] = style[COPIED[i]];
    mirror.style.position = 'absolute';
    mirror.style.visibility = 'hidden';
    mirror.style.top = '0';
    mirror.style.left = '-9999px';
    mirror.style.whiteSpace = 'pre-wrap';
    mirror.style.overflowWrap = 'break-word';
    mirror.textContent = field.value.slice(0, index);
    var marker = document.createElement('span');
    marker.textContent = '@';
    mirror.appendChild(marker);
    document.body.appendChild(mirror);
    var lineHeight = marker.offsetHeight;
    var x = marker.offsetLeft;
    var y = marker.offsetTop;
    document.body.removeChild(mirror);
    var rect = field.getBoundingClientRect();
    return {
      left: rect.left + x - field.scrollLeft,
      top: rect.top + y - field.scrollTop,
      height: lineHeight,
      field: rect,
    };
  }

  function place() {
    if (!open) return;
    // The server redrew the thread under it: its field is gone.
    if (!open.field.isConnected) {
      close();
      return;
    }
    var list = document.getElementById(LIST_ID);
    if (!list) return;
    var point = caretPoint(open.field, open.word.start);
    var vv = window.visualViewport;
    var areaTop = vv ? vv.offsetTop : 0;
    var areaBottom = vv ? vv.offsetTop + vv.height : document.documentElement.clientHeight;
    var areaWidth = document.documentElement.clientWidth;
    // Inside the field's box, however far the text has scrolled.
    var top = Math.min(Math.max(point.top, point.field.top), point.field.bottom - point.height);
    list.style.position = 'fixed';
    list.style.maxHeight = '';
    var width = list.offsetWidth;
    var height = list.offsetHeight;
    list.style.left = Math.max(8, Math.min(point.left, areaWidth - width - 8)) + 'px';
    var below = areaBottom - (top + point.height) - 12;
    var above = top - areaTop - 12;
    if (height <= below || below >= above) {
      list.style.top = top + point.height + 4 + 'px';
      list.style.maxHeight = Math.max(88, below) + 'px';
    } else {
      list.style.top = Math.max(areaTop + 8, top - 4 - Math.min(height, above)) + 'px';
      list.style.maxHeight = Math.max(88, above) + 'px';
    }
  }

  // ── The listeners ──

  function fieldEvent(event) {
    var target = event.target;
    if (target && target.hasAttribute && target.hasAttribute('data-mention-roster')) update(target);
  }

  document.addEventListener('input', fieldEvent);
  document.addEventListener('click', fieldEvent);
  document.addEventListener('keyup', fieldEvent);
  document.addEventListener('focusin', fieldEvent);
  document.addEventListener('focusout', function (event) {
    if (open && event.target === open.field) close();
  });

  // Before dialog.js's popup Escape and any listener inside the popup.
  window.addEventListener(
    'keydown',
    function (event) {
      if (!open || event.target !== open.field || event.isComposing) return;
      if (event.ctrlKey || event.metaKey || event.altKey) return;
      switch (event.key) {
        case 'ArrowDown':
          event.preventDefault();
          move(1);
          return;
        case 'ArrowUp':
          event.preventDefault();
          move(-1);
          return;
        case 'Enter':
        case 'Tab':
          if (event.shiftKey) {
            close();
            return;
          }
          event.preventDefault();
          choose(open.names[open.active]);
          return;
        case 'Escape':
        case 'Esc':
          event.preventDefault();
          dismissed = { field: open.field, start: open.word.start };
          close();
          return;
        default:
          return;
      }
    },
    true,
  );

  // A press on a name chooses it; the press must not take the focus from
  // the field first (which would close the list).
  function onOption(event) {
    var target = event.target;
    return target && target.closest ? target.closest('#' + LIST_ID + ' [data-mention-name]') : null;
  }
  document.addEventListener(
    'mousedown',
    function (event) {
      if (onOption(event) || (event.target && event.target.id === LIST_ID)) event.preventDefault();
    },
    true,
  );
  document.addEventListener('click', function (event) {
    var option = onOption(event);
    if (!option || !open) return;
    event.preventDefault();
    choose(option.getAttribute('data-mention-name'));
  });

  // Capture: a scroll inside a popup does not bubble.
  document.addEventListener('scroll', place, true);
  window.addEventListener('resize', place);
  if (window.visualViewport) {
    window.visualViewport.addEventListener('resize', place);
    window.visualViewport.addEventListener('scroll', place);
  }
})();
