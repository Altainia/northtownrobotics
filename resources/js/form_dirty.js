// "Nothing unsaved" for an editor's form (drafts spec §7), tracked in the
// browser: typing marks the form dirty, the server marks it clean after a
// save, and the controls that depend on it follow the mark.
//
// A form is an element marked data-dirty-form; its state is data-dirty="1"
// (dirty) or anything else (clean). An `input` or `change` inside it marks it,
// unless the control is inside [data-dirty-ignore]. A control that follows a
// form names it by id in data-dirty-for and carries:
//   data-dirty-label / data-clean-label   its text in each state;
//   data-clean-disabled="1"              disabled while the form is clean;
//   data-dirty-focus                      where focus goes (an element id)
//                                         when it is disabled while focused.
// The server owns neither the text nor the disabled state of these controls
// (it renders the clean words, enabled, which is what a browser without
// JavaScript keeps): this script sets both, after every DOM change Wt makes.
//
// While any form is dirty, every way out of the page asks:
//   * a link (Wt's internal-path links, ui::in_session links and page links
//     alike) asks "Discard what you've entered?" and does nothing when that
//     is declined;
//   * Back and Forward ask the same, through a guard entry in the history;
//   * anything else that unloads the page (closing the tab, typing an
//     address, a form post) gets the browser's own "Leave page?" prompt
//     (beforeunload).
//
// A form marked data-dirty-kept holds typing the server has already stored
// (the preview of unsaved changes, whose copy outlives the page): reloading,
// closing the tab and Back and Forward lose nothing, so it pushes no guard and
// raises no beforeunload. A link off the page still asks; when the question is
// confirmed and the form names a function in data-dirty-discard, that function
// (window[name], defined by the server like window.ntrBoardDrop) is called
// with the link's address in place of following it, so the server can discard
// what it kept and then go there itself. A link marked data-dirty-exempt never
// asks (Back to editing: the editor loads the kept typing again).
// A confirmed leave from a kept form clears every dirty form on the page.
//
// data-dirty-kept="restored" is an editor form the server has just filled
// from typing it stored (.restore(id), the editor reopened over the person's
// unsaved copy): dirty, so the bar offers Save draft, but kept, and with no
// discard function a kept form asks on no link either, because leaving loses
// nothing. The first new typing or change ends it (the guard is pushed
// then), and so does a clean.
//
// A form inside a <dialog> is marked, cleaned and followed by its controls
// like any other, but is none of the above's business: it pushes no guard,
// raises no beforeunload and asks on no link. The popup asks its own question
// when it is closed (dialog.js, ui::modal_dialog), and a guard entry pushed
// for it would be left behind in the history when the popup closes.
//
// The server calls window.ntrFormDirty.clean(id) after a successful save and
// .mark(id) after a change the browser did not type (an image picked in a
// popup); .settle(id) is a clean that waits for typing the server has not yet
// been sent (see settle below). src/widgets/dirty_form.hpp is its half. One set of delegated
// listeners, never a Wt JSlot (CLAUDE.md's JSlot hazard).
(function () {
  'use strict';

  var QUESTION = "Discard what you've entered?";

  function isDirty(form) {
    return !!form && form.getAttribute('data-dirty') === '1';
  }

  // A popup's form asks its own question (see the header).
  function inPopup(form) {
    return !!form.closest && form.closest('dialog') !== null;
  }

  // Typing the server has kept already (see the header).
  function kept(form) {
    return !!form && form.hasAttribute('data-dirty-kept');
  }

  // The dirty forms outside any <dialog>; with `withKept` false, only those
  // whose typing leaving the page would lose.
  function dirtyForms(withKept) {
    var found = [];
    var forms = document.querySelectorAll('[data-dirty-form]');
    for (var i = 0; i < forms.length; i++) {
      if (isDirty(forms[i]) && !inPopup(forms[i]) && (withKept || !kept(forms[i]))) found.push(forms[i]);
    }
    return found;
  }

  // Whether leaving the page would lose typing: a dirty form outside any
  // <dialog>, its typing not kept by the server.
  function anyDirty() {
    return dirtyForms(false).length > 0;
  }

  function sync() {
    var controls = document.querySelectorAll('[data-dirty-for]');
    for (var i = 0; i < controls.length; i++) {
      var control = controls[i];
      var form = document.getElementById(control.getAttribute('data-dirty-for'));
      if (!form) continue;
      var dirty = isDirty(form);
      var label = control.getAttribute(dirty ? 'data-dirty-label' : 'data-clean-label');
      // Only when different: every write is a DOM change the observer below
      // sees, and an unconditional one would never settle.
      if (label !== null && control.textContent !== label) control.textContent = label;
      if (control.hasAttribute('data-clean-disabled')) {
        var off = !dirty && control.getAttribute('data-clean-disabled') === '1';
        if (control.disabled !== off) {
          var hadFocus = document.activeElement === control;
          control.disabled = off;
          if (off && hadFocus) {
            var target = document.getElementById(control.getAttribute('data-dirty-focus') || '');
            if (target) target.focus();
          }
        }
      }
    }
  }

  // A form kept only because the server restored it (see the header): the
  // first change of the person's own ends that.
  function unrestore(form) {
    if (!form || form.getAttribute('data-dirty-kept') !== 'restored') return;
    form.removeAttribute('data-dirty-kept');
    if (isDirty(form) && !inPopup(form)) pushGuard();
  }

  // Whether a link off the page asks about this dirty form: not when the
  // server kept its typing and has nothing to discard on leaving.
  function asksOnLink(form) {
    return !kept(form) || form.hasAttribute('data-dirty-discard');
  }

  function mark(form) {
    if (!form || isDirty(form)) return;
    form.setAttribute('data-dirty', '1');
    sync();
    if (!inPopup(form) && !kept(form)) pushGuard();
  }

  function clean(form) {
    if (form) {
      if (form.getAttribute('data-dirty-kept') === 'restored') form.removeAttribute('data-dirty-kept');
      form.setAttribute('data-dirty', '0');
    }
    sync();
  }

  // Filled by the server from stored typing: dirty and kept (see the header).
  function restore(form) {
    if (!form) return;
    form.setAttribute('data-dirty-kept', 'restored');
    mark(form);
  }

  // Typing the server has not been told about yet: an `input` since the last
  // `change` inside the form. Wt sends a field to the server on its change,
  // so while this is set the server's view of the form is behind the page's.
  var TYPED = 'ntrTypedSinceChange';

  // A soft clean (the server found nothing unsaved after a change it was
  // sent): ignored while the form holds typing the server has not seen, which
  // its own change will report. Typing in a second field during the round
  // trip found the form already dirty and marked nothing, so an unconditional
  // clean here would drop it from every guard.
  function settle(form) {
    if (!form || form[TYPED]) return;
    clean(form);
  }

  function onEdit(event) {
    var target = event.target;
    if (!target || !target.closest) return;
    if (target.closest('[data-dirty-ignore]')) return;
    var form = target.closest('[data-dirty-form]');
    mark(form);
    unrestore(form);
    if (form) form[TYPED] = event.type === 'input';
  }

  document.addEventListener('input', onEdit, true);
  document.addEventListener('change', onEdit, true);

  window.addEventListener('beforeunload', function (event) {
    if (!anyDirty()) return undefined;
    event.preventDefault();
    // Older engines show the prompt only for a non-empty returnValue.
    event.returnValue = '';
    return '';
  });

  // Every way out of the page that does NOT unload it, where beforeunload
  // never fires: a link this session follows in place (a ui::in_session
  // link, in_session.js; any link Wt routes internally, such as the site
  // header's brand and main navigation, or the member area's Admin link) and
  // Back or Forward between this session's own history entries.
  //
  // Links: capture phase, so this runs before in_session.js's document
  // listener and before the link's own onclick (Wt's navigateInternalPath).
  // Any same-tab link off the page asks here, in our words; when it is
  // accepted the marks are cleared, so a link that does unload the document
  // is not asked about a second time by beforeunload.
  function leavesPage(link) {
    if (link.hasAttribute('download')) return false;
    var target = link.getAttribute('target');
    if (target && target !== '_self') return false;
    var href = link.getAttribute('href');
    if (!href || href.charAt(0) === '#') return false;
    var url;
    try {
      url = new URL(link.href, document.baseURI);
    } catch (e) {
      return false;
    }
    if (url.protocol !== 'http:' && url.protocol !== 'https:') return false;
    // Only a fragment of this very page: no navigation at all.
    return !(url.origin === location.origin && url.pathname === location.pathname && url.search === location.search && url.hash);
  }

  function clearAll() {
    var forms = document.querySelectorAll('[data-dirty-form]');
    for (var i = 0; i < forms.length; i++) forms[i].setAttribute('data-dirty', '0');
    sync();
  }

  document.addEventListener(
    'click',
    function (event) {
      if (event.defaultPrevented || event.button !== 0) return;
      if (event.ctrlKey || event.metaKey || event.shiftKey || event.altKey) return;
      var target = event.target && event.target.closest ? event.target : null;
      if (!target) return;
      var link = target.closest('a[href]');
      if (!link || link.hasAttribute('data-dirty-exempt')) return;
      var dirty = dirtyForms(true).filter(asksOnLink);
      if (dirty.length === 0 || !leavesPage(link)) return;
      if (!window.confirm(QUESTION)) {
        event.preventDefault();
        event.stopImmediatePropagation();
        return;
      }
      // A form whose typing the server kept: the server discards it, then
      // goes where the link points.
      var discard = null;
      for (var i = 0; i < dirty.length && !discard; i++) {
        // Only one of this site's own functions (ntr…), never a browser's.
        var name = kept(dirty[i]) ? dirty[i].getAttribute('data-dirty-discard') || '' : '';
        var fn = /^ntr[A-Za-z]+$/.test(name) ? window[name] : null;
        if (typeof fn === 'function') discard = fn;
      }
      // Discarded: nothing on this page is worth a second question.
      clearAll();
      if (discard) {
        event.preventDefault();
        event.stopImmediatePropagation();
        discard(link.href);
      }
    },
    true
  );

  // Back and Forward. While a form is dirty this page's history entry has a
  // copy on top of it (the guard: the same address and state, marked), so
  // Back first lands on the page's own entry, which changes nothing Wt can
  // see, and is answered here before Wt's own popstate listener. Declined, the
  // guard is put back; accepted, the marks are cleared and the Back is
  // repeated, now for real. Pushed with History's own pushState, past
  // history_path.js's wrapper: the address is already the browser's.
  var GUARD = 'ntrDirtyGuard';
  var nativePush = window.History && window.History.prototype.pushState;

  function guarded() {
    var state = window.history.state;
    return !!(state && typeof state === 'object' && state[GUARD]);
  }

  function pushGuard() {
    if (!nativePush || guarded()) return;
    var state = window.history.state;
    var copy = {};
    if (state && typeof state === 'object') {
      for (var key in state) {
        if (Object.prototype.hasOwnProperty.call(state, key)) copy[key] = state[key];
      }
    }
    copy[GUARD] = true;
    nativePush.call(window.history, copy, '', location.href);
  }

  window.addEventListener(
    'popstate',
    function (event) {
      if (!anyDirty()) return;
      // Leaving the guard for the page's own entry: nothing has moved yet.
      event.stopImmediatePropagation();
      if (!window.confirm(QUESTION)) {
        pushGuard();
        return;
      }
      clearAll();
      window.history.back();
    },
    true
  );

  window.ntrFormDirty = {
    mark: function (id) {
      var form = document.getElementById(id);
      mark(form);
      unrestore(form);
    },
    restore: function (id) {
      restore(document.getElementById(id));
    },
    clean: function (id) {
      clean(document.getElementById(id));
    },
    settle: function (id) {
      settle(document.getElementById(id));
    },
    sync: sync,
  };

  // Wt adds, replaces and removes the controls in its updates (a rebuilt
  // form, a new bar): bring each new one into line once the update is in.
  var pending = false;
  function schedule() {
    if (pending) return;
    pending = true;
    window.requestAnimationFrame(function () {
      pending = false;
      sync();
    });
  }
  function start() {
    sync();
    new MutationObserver(schedule).observe(document.documentElement, { childList: true, subtree: true });
  }
  if (document.readyState === 'loading') {
    document.addEventListener('DOMContentLoaded', start);
  } else {
    start();
  }
})();
