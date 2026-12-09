// "Nothing unsaved" for an editor's form (drafts spec §7), tracked in the
// browser: a field that differs from what it held when the form was loaded or
// last cleaned makes the form dirty, the server marks it clean after a save,
// and the controls that depend on it follow the mark.
//
// A form is an element marked data-dirty-form; its state is data-dirty="1"
// (dirty) or anything else (clean). Dirty is either of two things (a change
// undone is no change, confirmation popups spec):
//   * a field differs from its baseline: the value it held when the form was
//     loaded or last cleaned. A field typed and erased, a select moved and
//     moved back, a box ticked and unticked: clean again. Each control's
//     baseline is taken just before the person first touches the form (any
//     focus, press, key or edit inside it, but not a focus the browser moves
//     as a popup opens or closes) and forgotten on every clean, so a
//     value the server writes into a field nobody has touched is the
//     baseline, never a change. Controls inside [data-dirty-ignore], and
//     those of a form nested in this one, are not compared;
//   * the server marked it (.mark, .restore, or data-dirty="1" as rendered):
//     a change the browser did not type (an image picked in a popup, a chip
//     added, an editor restored from a stored copy), which stays until a
//     clean or settle, so a picked key typed back stays dirty. A field whose
//     change the server hears of (an image key typed and left) is not
//     marked: .check(id) judges the fields again, so that key typed back is
//     clean.
// A control that follows a form names it by id in data-dirty-for and carries:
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
//     alike) is held, and "Discard what you've entered?" is asked in the
//     site's own popup (#leave-dialog, built by site_shell.cpp on every
//     page): Keep editing (focused, or Escape, Close, a click outside) stays
//     put; Discard clears the marks and clicks the link again, letting that
//     click through to in_session.js and Wt's own handlers;
//   * Back and Forward ask the same, through a guard entry in the history:
//     Keep editing puts the guard back, Discard steps back for real;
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
// The server calls window.ntrFormDirty.clean(id) after a successful save,
// .check(id) after it heard of a field typed (an image key) and .mark(id)
// after a change the browser did not type (an image picked in a popup, a chip
// added); .settle(id) is a
// clean that waits for typing the server has not yet been sent (see settle
// below). A clean or settle drops the server's mark and
// takes the fields as they now are as the new baselines.
// What a field holds and when it differs is resources/js/field_value.js's
// rule, shared with dialog.js and loaded before this file.
// src/widgets/dirty_form.hpp is its half. One set of delegated listeners,
// never a Wt JSlot (CLAUDE.md's JSlot hazard).
//
// A drafted editor's form (data-working-copy, ui::track_working) is stored as
// the person goes by resources/js/working_copy.js, so its guard here is
// reduced to "a store pending or failed" (working-copy spec): a same-tab link
// waits for a pending store and follows once it lands, asking only if it
// fails ("Your last changes aren't saved yet. Leave anyway?", in the same
// #leave-dialog); beforeunload asks only while a store is pending or failed;
// Back sends what is waiting and asks nothing, with no guard entry. When
// everything is stored, leaving asks nothing.
(function () {
  'use strict';

  var QUESTION = "Discard what you've entered?";
  // The working-copy forms' question (see the header), and the answer that
  // leaves.
  var WORKING_QUESTION = "Your last changes aren't saved yet. Leave anyway?";
  var WORKING_LEAVE = 'Leave';

  // ── Working-copy forms (see the header) ─────────────────────────────────

  // A failed store's question answered Leave: beforeunload does not ask again
  // as the link unloads the page.
  var leftWorking = false;

  function workingIds(which) {
    var found = [];
    var copy = window.ntrWorkingCopy;
    if (!copy) return found;
    var forms = document.querySelectorAll('[data-working-copy]');
    for (var i = 0; i < forms.length; i++) {
      var form = forms[i];
      if (!form.id || (form.closest && form.closest('dialog'))) continue;
      if (copy[which](form.id)) found.push(form.id);
    }
    return found;
  }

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

  // ── Baselines (see the header) ──────────────────────────────────────────

  // What a field holds and when it differs from its baseline is
  // field_value.js's rule, shared with dialog.js; which controls count, and
  // the baselines themselves, are this file's.
  var FIELDS = window.ntrFieldValue;
  var baselines = FIELDS.baselines('ntrBaseline');

  // Every control of `form`, its own and not a nested form's.
  function ownControls(form) {
    var found = [];
    var all = form.querySelectorAll('input, select, textarea');
    for (var i = 0; i < all.length; i++) {
      if (all[i].closest('[data-dirty-form]') === form) found.push(all[i]);
    }
    return found;
  }

  // The controls whose values make `form` dirty: those with a value, outside
  // data-dirty-ignore.
  function controlsOf(form) {
    return ownControls(form).filter(function (control) {
      return FIELDS.hasValue(control) && !control.closest('[data-dirty-ignore]');
    });
  }

  // Every control of `form` without a baseline takes its current value as
  // one. Called before anything inside the form can change a value.
  function takeBaselines(form) {
    baselines.take(controlsOf(form));
  }

  // A nested form's controls keep theirs.
  function forgetBaselines(form) {
    baselines.forget(ownControls(form));
  }

  function differs(form) {
    return baselines.differs(controlsOf(form));
  }

  // The server's mark: as rendered (data-dirty="1", the preview of a copy)
  // until the first call says otherwise.
  var MARK = 'ntrServerMark';
  function marked(form) {
    if (!(MARK in form)) form[MARK] = form.getAttribute('data-dirty') === '1';
    return form[MARK];
  }

  // Brings data-dirty, the controls following it and the guard into line
  // with the server's mark and the fields.
  function recompute(form) {
    if (!form) return;
    var dirty = marked(form) || differs(form);
    if (dirty === isDirty(form)) return;
    form.setAttribute('data-dirty', dirty ? '1' : '0');
    sync();
    if (dirty && !inPopup(form) && !kept(form)) pushGuard();
  }

  function mark(form) {
    if (!form) return;
    form[MARK] = true;
    recompute(form);
  }

  function clean(form) {
    if (form) {
      if (form.getAttribute('data-dirty-kept') === 'restored') form.removeAttribute('data-dirty-kept');
      form[MARK] = false;
      forgetBaselines(form);
      form.setAttribute('data-dirty', '0');
    }
    sync();
  }

  // The server heard of a field changed (an image key typed and left):
  // judged by the fields, as typing is, so a key put back is no change. A
  // pick also comes here, and is then marked (.mark) on its own.
  function check(form) {
    if (!form) return;
    recompute(form);
    if (differs(form)) unrestore(form);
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
    if (!form) return;
    // Edited with no touch seen first: what it held is not known.
    if (target.matches && target.matches('input, select, textarea')) baselines.unknown(target);
    recompute(form);
    unrestore(form);
    form[TYPED] = event.type === 'input';
  }

  // Before a value can change: focus, a press (a label ticks its box without
  // focusing anything), a key, and beforeinput (a paste or a drop).
  function onTouch(event) {
    var target = event.target;
    if (!target || !target.closest) return;
    // Not a focus the browser moves itself as a popup opens or closes
    // (field_value.js).
    if (!FIELDS.isTouch(event)) return;
    var form = target.closest('[data-dirty-form]');
    if (form) takeBaselines(form);
  }

  document.addEventListener('focusin', onTouch, true);
  document.addEventListener('pointerdown', onTouch, true);
  document.addEventListener('keydown', onTouch, true);
  document.addEventListener('beforeinput', onTouch, true);
  document.addEventListener('input', onEdit, true);
  document.addEventListener('change', onEdit, true);

  window.addEventListener('beforeunload', function (event) {
    if (!anyDirty() && (leftWorking || workingIds('unsaved').length === 0)) return undefined;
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
  // discarded the marks are cleared, so a link that does unload the document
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
    for (var i = 0; i < forms.length; i++) {
      forms[i][MARK] = false;
      forgetBaselines(forms[i]);
      forms[i].setAttribute('data-dirty', '0');
    }
    sync();
  }

  // The leave question (site_shell.cpp's #leave-dialog, a native dialog built by
  // ui::add_scripted_question (confirm_popup.cpp), which this script opens and closes alone; dialog.js gives it Escape, Close and
  // the outside click, each of which closes it). `leaving` is what is waiting
  // on the answer: a link ({link, discard}) or a Back ({back: true}). Any
  // close that is not Discard is Keep editing.
  var LEAVE = 'leave-dialog';
  var leaving = null;
  // The link Discard re-dispatches: the click listener below lets this one
  // click through, so in_session.js and Wt's own handlers follow it as they
  // would have followed the first.
  var passing = null;

  // The question and the answer that leaves, in the words for what is asked
  // about: typing (the dialog as built) or a working copy's failed store.
  function wordQuestion(dialog, working) {
    var title = document.getElementById(LEAVE + '-title');
    var leave = document.getElementById('leave-discard');
    if (title) {
      if (title.ntrBuilt === undefined) title.ntrBuilt = title.textContent;
      var question = working ? WORKING_QUESTION : title.ntrBuilt;
      if (title.textContent !== question) title.textContent = question;
    }
    if (leave) {
      if (leave.ntrBuilt === undefined) leave.ntrBuilt = leave.textContent;
      var answer = working ? WORKING_LEAVE : leave.ntrBuilt;
      if (leave.textContent !== answer) leave.textContent = answer;
    }
  }

  function leaveDialog() {
    var dialog = document.getElementById(LEAVE);
    return dialog && dialog.tagName === 'DIALOG' && window.ntrDialog ? dialog : null;
  }

  // Asks; false when there is no popup to ask in (a page without the site
  // shell), and the caller asks the browser's way instead.
  function ask(what) {
    var dialog = leaveDialog();
    if (!dialog) return false;
    if (!dialog.ntrLeaveBound) {
      dialog.ntrLeaveBound = true;
      // A close event is dispatched some time after the close, and may come
      // after the dialog was opened again for the next question: one that
      // finds it open is an earlier close's, and answers nothing.
      dialog.addEventListener('close', function (event) {
        if (event.target === dialog && leaving && !dialog.open) answer(false);
      });
    }
    leaving = what;
    wordQuestion(dialog, !!what.working);
    // No report: the server never hears of this dialog.
    window.ntrDialog.open(LEAVE, null);
    // showModal() focuses the autofocus button; said again in case a browser
    // focused the Close button first.
    window.ntrDialog.focus('leave-keep');
    return true;
  }

  function answer(discarding) {
    var what = leaving;
    leaving = null;
    if (!what) return;
    var dialog = leaveDialog();
    if (dialog && dialog.open) window.ntrDialog.close(LEAVE);
    if (!discarding) {
      // The guard Back used up, put back.
      if (what.back) pushGuard();
      return;
    }
    // Discarded: nothing on this page is worth a second question.
    clearAll();
    if (what.working) leftWorking = true;
    if (what.back) {
      window.history.back();
    } else if (what.discard) {
      what.discard(what.link.href);
    } else if (what.link.isConnected) {
      passing = what.link;
      try {
        what.link.click();
      } finally {
        passing = null;
      }
    } else {
      // Wt redrew the link while the question was open: there is no click to
      // let through, so its address is loaded.
      location.assign(what.link.href);
    }
  }

  // Keep editing and Discard. Delegated, as dialog.js's own actions are.
  document.addEventListener('click', function (event) {
    var button = event.target && event.target.closest ? event.target.closest('[data-leave-action]') : null;
    if (!button || !button.closest('#' + LEAVE)) return;
    event.preventDefault();
    answer(button.getAttribute('data-leave-action') === 'discard');
  });

  document.addEventListener(
    'click',
    function (event) {
      if (event.defaultPrevented || event.button !== 0) return;
      if (event.ctrlKey || event.metaKey || event.shiftKey || event.altKey) return;
      var target = event.target && event.target.closest ? event.target : null;
      if (!target) return;
      var link = target.closest('a[href]');
      if (!link || link.hasAttribute('data-dirty-exempt')) return;
      // Discard's own click, through to the link's handlers.
      if (link === passing) return;
      var dirty = dirtyForms(true).filter(asksOnLink);
      if (dirty.length === 0) {
        if (leavesPage(link)) holdForWorkingCopy(event, link);
        return;
      }
      if (!leavesPage(link)) return;
      // A form whose typing the server kept: on Discard the server discards
      // it, then goes where the link points.
      var discard = null;
      for (var i = 0; i < dirty.length && !discard; i++) {
        // Only one of this site's own functions (ntr…), never a browser's.
        var name = kept(dirty[i]) ? dirty[i].getAttribute('data-dirty-discard') || '' : '';
        var fn = /^ntr[A-Za-z]+$/.test(name) ? window[name] : null;
        if (typeof fn === 'function') discard = fn;
      }
      // Held: the answer decides.
      event.preventDefault();
      event.stopImmediatePropagation();
      if (ask({ link: link, discard: discard })) return;
      if (!window.confirm(QUESTION)) return;
      leaving = { link: link, discard: discard };
      answer(true);
    },
    true
  );

  // A link off a page whose working copy is not all stored: a pending store is
  // waited for and the link followed once it lands; a failed one (now, or
  // while waiting) asks. Nothing waiting: the link goes as it is.
  function followLink(link) {
    if (link.isConnected) {
      passing = link;
      try {
        link.click();
      } finally {
        passing = null;
      }
    } else {
      location.assign(link.href);
    }
  }

  function holdForWorkingCopy(event, link) {
    var unsaved = workingIds('unsaved');
    if (unsaved.length === 0) return;
    event.preventDefault();
    event.stopImmediatePropagation();
    // A second click while the first waits is the same leave, not another.
    if (link.ntrWorkingHeld) return;
    link.ntrWorkingHeld = true;
    var release = function () {
      link.ntrWorkingHeld = false;
    };
    var askNow = function () {
      release();
      if (ask({ link: link, discard: null, working: true })) return;
      if (window.confirm(WORKING_QUESTION)) followLink(link);
    };
    var failed = unsaved.filter(function (id) {
      return window.ntrWorkingCopy.failed(id) && !window.ntrWorkingCopy.pending(id);
    });
    if (failed.length > 0) {
      askNow();
      return;
    }
    var left = unsaved.length;
    var allStored = true;
    unsaved.forEach(function (id) {
      window.ntrWorkingCopy.whenStored(id, function (ok) {
        allStored = allStored && ok;
        left -= 1;
        if (left > 0) return;
        if (allStored) {
          release();
          followLink(link);
        } else askNow();
      });
    });
  }

  // Back and Forward. While a form is dirty this page's history entry has a
  // copy on top of it (the guard: the same address and state, marked), so
  // Back first lands on the page's own entry, which changes nothing Wt can
  // see, and is answered here before Wt's own popstate listener. Kept, the
  // guard is put back; discarded, the marks are cleared and the Back is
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
      if (!anyDirty()) {
        // A working copy's waiting typing goes now, ahead of Wt's own
        // handling of the Back, which cannot wait for it.
        workingIds('pending').forEach(function (id) {
          window.ntrWorkingCopy.flush(id);
        });
        return;
      }
      // Leaving the guard for the page's own entry: nothing has moved yet.
      event.stopImmediatePropagation();
      // Already asking: a second step back while the question is open is not
      // answered (docs/known-issues.md, a multi-step jump). While it asks
      // about a link, this Back used up the guard and nothing would put it
      // back (Keep editing does so only for a Back's question): put it back
      // now, so the Back after a Keep editing still asks.
      if (leaving) {
        if (!leaving.back) pushGuard();
        return;
      }
      if (ask({ back: true })) return;
      leaving = { back: true };
      answer(window.confirm(QUESTION));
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
    check: function (id) {
      check(document.getElementById(id));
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
