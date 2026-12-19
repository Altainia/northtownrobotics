// The browser half of ui::modal_dialog (src/widgets/modal_dialog.hpp): a
// native <dialog>, opened with showModal() so the page behind it is inert and
// Escape closes it.
//
// The server opens and closes it through ntrDialog.open/close. A close the
// browser makes on its own is reported back from the native `close` event
// through the callback open() was given, which emits the widget's
// "dialog-closed" JSignal.
//
// Close requests are this file's, not the server's: Escape, the visible
// Close button (data-dialog-action="request-close", a client-only click) and a click
// outside the dialog — except an Escape something inside has already handled
// (defaultPrevented), a click outside while something inside that closes
// first is open (data-closes-first), and the rest of the double click that
// opened the popup (below). A clean dialog closes. A dirty one asks
// instead — one where a field differs from what it held when the popup opened
// or was last cleaned (ntrDialog.clean), or that the server marked
// (ntrDialog.dirtyFrom, a choice made with buttons) since; a field typed and
// erased is no change: the server-rendered close
// question, its own <dialog id="<id>-confirm" data-dialog-question> nested in
// the popup, opened with showModal() over it. Keep editing (or Escape, or the
// question's own cancel) closes only the question and puts focus back where it
// was; Discard closes both. A server close never asks.
//
// Focus on close is the browser's: a modal <dialog> returns it to the element
// that had it when showModal() ran, the Review button that opened it. The one
// exception is a close the server names a target for (the row that button sat
// in has just been removed), which every close, whoever made it, applies
// here.
//
// Dialogs nest (a popup's own confirmation popup, the task quick look's
// archive): every event belongs to the innermost dialog that holds its
// target (mine(), below), so an inner Escape, typing or focus is never read
// as the outer one's, and the outer dialog is not asked to close or marked
// dirty by it.
//
// Also the arrow keys of a tablist inside one (below).
//
// Loaded by site_shell.cpp and modal_dialog.cpp via WApplication::require(),
// which loads a URL once per session however many widgets ask for it.
(function () {
  var FOCUSABLE = 'a[href], button, input, select, textarea, [tabindex]';

  // A heading named as the target cannot take focus by itself; it is given
  // tabindex="-1" now, by script, so it is never a tab stop for anyone else.
  function focusOn(element) {
    if (!element || !element.isConnected) return;
    if (!element.matches(FOCUSABLE)) element.setAttribute('tabindex', '-1');
    element.focus();
  }

  // A focus target the server names, by id. It may not be on the page yet:
  // Wt sends a widget's doJavaScript with that widget's own update, and the
  // order in which it writes one update's widgets is not the tree's, so the
  // dialog's script can run before a sibling's new content (the board's
  // redrawn card, for one) is in the DOM. Every update in a response is
  // applied before a timeout runs, so one that is missing now is looked
  // for once more then.
  function focusById(id) {
    if (!id) return;
    var element = document.getElementById(id);
    if (element) {
      focusOn(element);
      return;
    }
    setTimeout(function () {
      focusOn(document.getElementById(id));
    }, 0);
  }

  // Each close is queued, at the moment it is made, with what belongs to IT:
  // the focus target the server named, and the report for the open it ends.
  // The native `close` event that follows is dispatched asynchronously, so by
  // the time it runs the server may already have re-opened the dialog with a
  // new report; reading dialog state then would apply one use's close to the
  // next. A server close() needs no report (the server already knows), so it
  // queues none; a close request answered here (Escape, Close, an outside
  // click, Discard) queues the current open's as it calls dialog.close(), and
  // a native `cancel` this file did not prevent queues it from that event,
  // which fires synchronously before the close.
  function bind(dialog) {
    if (dialog.ntrBound) return;
    dialog.ntrBound = true;
    dialog.ntrQueue = [];
    dialog.ntrDirty = false;

    // A popup may hold another (the task quick look holds the editor's own
    // archive confirmation), and every event inside the inner one bubbles,
    // or is captured, through the outer one too. An event belongs to the
    // innermost <dialog> around its target, and only that one acts on it:
    // the outer neither marks the inner's typing as its own work nor treats
    // the inner's Escape as its own close request.
    function mine(event) {
      var target = event.target;
      return !!target && !!target.closest && target.closest('dialog') === dialog;
    }

    // Before a field in the content can change (focus, a press, a key, a
    // paste or drop), every field without a baseline takes its value as one.
    // A field edited with none (autofill) has an unknown baseline: changed.
    function inContent(event) {
      if (!mine(event)) return false;
      var body = bodyOf(dialog);
      return !!body && body.contains(event.target);
    }
    function touch(event) {
      if (inContent(event) && window.ntrFieldValue.isTouch(event)) popupBaselines().take(fieldsOf(dialog));
    }
    function edited(event) {
      if (!inContent(event)) return;
      if (isWork(event.target)) popupBaselines().unknown(event.target);
    }
    dialog.addEventListener('focusin', touch, true);
    dialog.addEventListener('pointerdown', touch, true);
    dialog.addEventListener('keydown', touch, true);
    dialog.addEventListener('beforeinput', touch, true);
    dialog.addEventListener('input', edited, true);
    dialog.addEventListener('change', edited, true);

    // The last control in the content that had focus: where Keep editing
    // returns to. Not simply the focus at the moment of the request, which
    // for a click on Close is Close itself and for an outside click is
    // wherever the browser put it.
    dialog.addEventListener('focusin', function (event) {
      if (!mine(event)) return;
      var body = bodyOf(dialog);
      if (body && body.contains(event.target)) dialog.ntrLastFocus = event.target;
    });

    // Escape, in the capture phase so it is seen before anything inside
    // gets it, and prevented so no native `cancel` follows. Intercepting
    // `cancel` instead does not work: Chromium makes a cancel uncancellable
    // when there has been no user activation since the last one, and Escape
    // is not an activation, so a second Escape would force the close.
    dialog.addEventListener(
      'keydown',
      function (event) {
        if (event.key !== 'Escape' && event.key !== 'Esc') return;
        // An inner popup's Escape: let it through untouched, to the inner
        // popup's own listener.
        if (!mine(event)) return;
        // Already handled by something inside that Escape closes first (the
        // assignee picker's open list, assignee_picker.js): not a close
        // request, and its default (the native cancel) is already stopped.
        if (event.defaultPrevented) return;
        dialog.ntrNativeEscape = false;
        if (escapeBelongsToControl(event.target)) {
          // An open select closes, a search field empties: that keypress is
          // theirs, and the popup neither closes nor asks.
          dialog.ntrNativeEscape = true;
          return;
        }
        event.preventDefault();
        requestClose(dialog);
      },
      true,
    );

    // Defensive. A keypress left to a control above should never reach the
    // dialog's own Escape handling; if a browser sends a `cancel` for it
    // anyway, refuse that one. Any other cancel (one that no keydown above
    // prevented) is still a close request; a cancel that cannot be
    // cancelled closes regardless, and the `close` below reports it.
    // Only the dialog's own cancel: a file input fires a `cancel` that
    // bubbles when its chooser is dismissed, which is no close request.
    dialog.addEventListener('cancel', function (event) {
      if (event.target !== dialog) return;
      if (dialog.ntrNativeEscape) {
        dialog.ntrNativeEscape = false;
        event.preventDefault();
        return;
      }
      if (dirty(dialog) || questionShowing(dialog)) {
        event.preventDefault();
        if (!questionShowing(dialog)) showQuestion(dialog);
        return;
      }
      dialog.ntrQueue.push({ report: dialog.ntrReport, focus: null });
    });

    // An outside click: the press AND the release both on the <dialog>
    // element itself, outside its box. A selection dragged out of a field
    // and released over the backdrop started inside, so it is not one; a
    // press on the dialog's own border targets the dialog but is inside the
    // box, so neither is that. Below 48rem the dialog fills the viewport and
    // there is no outside.
    //
    // While something inside is open that closes first (data-closes-first
    // with anything in it: the assignee picker's list), a press outside
    // closes that, through its own listener, and not the dialog.
    //
    // Never the second click of a double click, nor a press begun before the
    // popup opened: a popup opens one round trip after the click that asked
    // for it, and the rest of that double click lands here, on the backdrop
    // where the opener was. The press's own count arrives with the
    // compatibility mousedown that follows pointerdown (a PointerEvent's
    // detail is always 0); a touch has none before its pointerup.
    dialog.addEventListener('pointerdown', function (event) {
      dialog.ntrPressedOutside =
        event.target === dialog &&
        outsideBox(dialog, event) &&
        !nestedOpen(dialog) &&
        !(typeof dialog.ntrOpenedAt === 'number' && event.timeStamp < dialog.ntrOpenedAt);
    });
    dialog.addEventListener('mousedown', function (event) {
      if (event.detail >= 2) dialog.ntrPressedOutside = false;
    });
    dialog.addEventListener('pointerup', function (event) {
      var pressed = dialog.ntrPressedOutside;
      dialog.ntrPressedOutside = false;
      if (pressed && event.target === dialog && outsideBox(dialog, event)) requestClose(dialog);
    });

    dialog.addEventListener('close', function () {
      hideQuestion(dialog);
      forget(dialog);
      var entry = dialog.ntrQueue.shift() || { report: dialog.ntrReport, focus: null };
      if (entry.focus) focusById(entry.focus);
      if (entry.report) entry.report();
    });
  }

  // ── What the popup held when it opened (a change undone is no change) ──

  // The rule for what a field holds and when it differs is field_value.js's,
  // shared with form_dirty.js. The baselines are the popup's own: a tracked
  // form inside a popup is cleaned by its own rules, the popup by its own.
  var baselines = null;
  function popupBaselines() {
    if (!baselines) baselines = window.ntrFieldValue.baselines('ntrDialogBaseline');
    return baselines;
  }

  // Opening and closing a popup moves focus (into it, or back to its
  // opener) at once, often in the middle of the server's response, before
  // the rest of it has written its values: that focus is the browser's, not
  // the person's, so it takes no baselines, here or in form_dirty.js
  // (field_value.js has the Revert changes… case this was for).
  function quietly(fn) {
    return window.ntrFieldValue.quietly(fn);
  }

  // The popup's work: every control with a value in its own content (never
  // its close question's, nor a nested popup's), outside data-dialog-ignore
  // (a filter: closing after a search loses nothing). Never a picker tile,
  // which is a button.
  function isWork(element) {
    return window.ntrFieldValue.hasValue(element) && !element.closest('[data-dialog-ignore]');
  }

  // The controls of the popup's own content, whether they count or not.
  function ownControls(dialog) {
    var body = bodyOf(dialog);
    if (!body) return [];
    var found = [];
    var all = body.querySelectorAll('input, select, textarea');
    for (var i = 0; i < all.length; i++) {
      if (all[i].closest('dialog') === dialog) found.push(all[i]);
    }
    return found;
  }

  function fieldsOf(dialog) {
    return ownControls(dialog).filter(isWork);
  }

  // Dirty: the server's mark (dirtyFrom), or a field that differs from its
  // baseline.
  function dirty(dialog) {
    return dialog.ntrDirty || popupBaselines().differs(fieldsOf(dialog));
  }

  // Clean: no mark, and the fields as they are now are the baselines (taken
  // again at the next touch). A nested popup's fields keep theirs.
  function forget(dialog) {
    dialog.ntrDirty = false;
    popupBaselines().forget(ownControls(dialog));
  }

  // Whether this Escape is the control's own. A search field with text in it
  // empties. A select whose list is open closes it — and in most browsers
  // that keypress never reaches the page at all, since the open list is the
  // browser's own widget; `:open` (where supported) covers one that does.
  function escapeBelongsToControl(target) {
    if (!target || !target.tagName) return false;
    if (target.tagName === 'SELECT') {
      try {
        return target.matches(':open');
      } catch (unsupported) {
        return false;
      }
    }
    return target.tagName === 'INPUT' && (target.type || '').toLowerCase() === 'search' && target.value !== '';
  }

  // Open means something in it AND on screen: assignee_picker.js hides its
  // list (visibility) while the field is scrolled out of the popup's view,
  // and a list nobody can see must not swallow the popup's own close.
  function nestedOpen(dialog) {
    var nested = dialog.querySelectorAll('[data-closes-first]');
    for (var i = 0; i < nested.length; ++i) {
      // data-closing: its close is asked for and on its way (assignee_picker.js).
      if (!nested[i].firstElementChild || nested[i].hasAttribute('data-closing')) continue;
      var style = getComputedStyle(nested[i]);
      if (style.display !== 'none' && style.visibility !== 'hidden') return true;
    }
    return false;
  }

  function outsideBox(dialog, event) {
    var box = dialog.getBoundingClientRect();
    return (
      event.clientX < box.left || event.clientX > box.right || event.clientY < box.top || event.clientY > box.bottom
    );
  }

  // The popup's own content: its direct child, never the body of a dialog
  // nested in it (its close question, a confirmation popup).
  function bodyOf(dialog) {
    return dialog.querySelector(':scope > .modal-dialog-body');
  }

  // The close question (modal_dialog.cpp): a <dialog> nested in the popup,
  // opened over it. Its events are its own (mine(), above, gives the popup
  // none of them), and its answers are the popup's: Escape, a native cancel
  // and Keep editing keep the popup; Discard closes it.
  function question(dialog) {
    var element = document.getElementById(dialog.id + '-confirm');
    if (!element || element.tagName !== 'DIALOG') return null;
    bindQuestion(element, dialog);
    return element;
  }

  function bindQuestion(asking, dialog) {
    if (asking.ntrQuestionBound) return;
    asking.ntrQuestionBound = true;
    // In the capture phase, as the popup's own Escape is, and prevented so no
    // native cancel follows: Escape answers Keep editing.
    asking.addEventListener(
      'keydown',
      function (event) {
        if (event.key !== 'Escape' && event.key !== 'Esc') return;
        event.preventDefault();
        keep(dialog);
      },
      true,
    );
    asking.addEventListener('cancel', function (event) {
      if (event.target !== asking) return;
      event.preventDefault();
      keep(dialog);
    });
    // A close this file did not make (a cancel the browser would not let be
    // prevented): still Keep editing, so focus goes back into the popup.
    asking.addEventListener('close', function (event) {
      if (event.target !== asking) return;
      if (asking.ntrClosing) {
        asking.ntrClosing = false;
        return;
      }
      if (dialog.open) restoreFocus(dialog);
    });
  }

  function questionShowing(dialog) {
    var asking = question(dialog);
    return !!asking && asking.open;
  }

  function hideQuestion(dialog) {
    var asking = question(dialog);
    if (!asking || !asking.open) return;
    asking.ntrClosing = true;
    quietly(function () {
      asking.close();
    });
  }

  function showQuestion(dialog) {
    var asking = question(dialog);
    if (!asking) {
      // No question rendered: nothing can ask, so nothing is kept from closing.
      discard(dialog);
      return;
    }
    dialog.ntrReturn = dialog.ntrLastFocus || null;
    if (!asking.open) {
      quietly(function () {
        asking.showModal();
      });
    }
    // showModal() focuses the autofocus button; said again in case a browser
    // put it on the first control instead.
    focusOn(document.getElementById(dialog.id + '-keep'));
  }

  function requestClose(dialog) {
    if (!dialog.open) return;
    // Already asking: a further request does nothing more.
    if (questionShowing(dialog)) return;
    if (dirty(dialog)) {
      showQuestion(dialog);
      return;
    }
    discard(dialog);
  }

  // Keep editing: the question closes, the popup stays, and focus goes back
  // where it was.
  function keep(dialog) {
    hideQuestion(dialog);
    restoreFocus(dialog);
  }

  function restoreFocus(dialog) {
    var back = dialog.ntrReturn;
    dialog.ntrReturn = null;
    if (back && back.isConnected && bodyOf(dialog) && bodyOf(dialog).contains(back)) {
      focusOn(back);
    } else {
      var body = bodyOf(dialog);
      var first = body ? body.querySelector(FOCUSABLE) : null;
      if (first) first.focus();
    }
  }

  // Close, reporting this open's close to the server. Focus follows the
  // ordinary close rule: back to the opener, unless the server names a
  // target from its closed() handler.
  function discard(dialog) {
    if (!dialog.open) return;
    // The question first, so the popup's own close returns focus to its
    // opener rather than into the closed popup.
    hideQuestion(dialog);
    forget(dialog);
    dialog.ntrQueue.push({ report: dialog.ntrReport, focus: null });
    quietly(function () {
      dialog.close();
    });
  }

  function byId(id) {
    var dialog = document.getElementById(id);
    if (dialog) bind(dialog);
    return dialog;
  }

  // The WAI-ARIA tab pattern's keys, for any role="tablist" (the image
  // picker's, admin/image_picker.cpp): Left and Right move to the previous
  // and next tab, wrapping, Home and End to the first and last. Activation is
  // automatic: the tab is focused and clicked, and the server shows its panel
  // and moves aria-selected and the one tabindex="0" onto it. Delegated from
  // the document, so a tablist built after this script loaded — every picker
  // is — needs nothing of its own.
  document.addEventListener('keydown', function (event) {
    var tab = event.target && event.target.closest ? event.target.closest('[role="tab"]') : null;
    if (!tab) return;
    var list = tab.closest('[role="tablist"]');
    if (!list) return;
    var tabs = Array.prototype.slice.call(list.querySelectorAll('[role="tab"]'));
    var at = tabs.indexOf(tab);
    var next;
    switch (event.key) {
      case 'ArrowRight': next = (at + 1) % tabs.length; break;
      case 'ArrowLeft': next = (at - 1 + tabs.length) % tabs.length; break;
      case 'Home': next = 0; break;
      case 'End': next = tabs.length - 1; break;
      default: return;
    }
    event.preventDefault();
    tabs[next].focus();
    if (tabs[next].getAttribute('aria-selected') !== 'true') tabs[next].click();
  });

  // Close, Keep editing and Discard (modal_dialog.cpp marks each with
  // data-dialog-action). Delegated from the document, so a dialog built
  // after this script loaded — or drawn in a page's first, plain-HTML
  // response and upgraded afterwards — needs nothing of its own. They used
  // to be Wt client functions defined for each button, which a page load
  // (as opposed to an update) never delivered.
  document.addEventListener('click', function (event) {
    var button = event.target && event.target.closest ? event.target.closest('[data-dialog-action]') : null;
    if (!button) return;
    var dialog = button.closest('dialog');
    if (!dialog) return;
    // Keep editing and Discard sit in the close question, which answers for
    // the popup it is nested in.
    if (dialog.hasAttribute('data-dialog-question')) {
      dialog = dialog.parentElement ? dialog.parentElement.closest('dialog') : null;
      if (!dialog) return;
    }
    bind(dialog);
    switch (button.getAttribute('data-dialog-action')) {
      case 'request-close': requestClose(dialog); break;
      case 'keep': keep(dialog); break;
      case 'discard': discard(dialog); break;
      default: return;
    }
    event.preventDefault();
  });

  window.ntrDialog = {
    open: function (id, report) {
      var dialog = byId(id);
      if (!dialog) return;
      dialog.ntrReport = report;
      forget(dialog);
      dialog.ntrReturn = null;
      dialog.ntrLastFocus = null;
      hideQuestion(dialog);
      if (!dialog.open) {
        quietly(function () {
          dialog.showModal();
        });
      }
      // For the double-click guards (here and confirm.js): a press before
      // this moment belongs to the click that opened it.
      dialog.ntrOpenedAt = performance.now();
    },
    // A server close: never asks.
    close: function (id, focusId) {
      var dialog = byId(id);
      if (!dialog) return;
      hideQuestion(dialog);
      forget(dialog);
      if (!dialog.open) {
        if (focusId) focusById(focusId);
        return;
      }
      dialog.ntrQueue.push({ report: null, focus: focusId || null });
      quietly(function () {
        dialog.close();
      });
    },
    focus: function (id) {
      focusById(id);
    },
    // The visible Close button's click.
    requestClose: function (id) {
      var dialog = byId(id);
      if (dialog) requestClose(dialog);
    },
    keep: function (id) {
      var dialog = byId(id);
      if (dialog) keep(dialog);
    },
    discard: function (id) {
      var dialog = byId(id);
      if (dialog) discard(dialog);
    },
    // A choice the content made with buttons, which fire no input or change
    // for noteWork to see (the assignee picker's Add and Remove): marks the
    // innermost open popup holding element `id` dirty. Nothing when the
    // element is in no open popup, as on the full task page.
    dirtyFrom: function (id) {
      // getElementById, not byId: byId binds what it finds as a dialog.
      var element = document.getElementById(id);
      var dialog = element && element.closest ? element.closest('dialog') : null;
      if (!dialog || !dialog.open) return;
      bind(dialog);
      dialog.ntrDirty = true;
    },
    // dirtyFrom withdrawn (the choice it marked for is undone): the popup
    // is judged by its fields again, their baselines kept.
    undirtyFrom: function (id) {
      var element = document.getElementById(id);
      var dialog = element && element.closest ? element.closest('dialog') : null;
      if (!dialog || !dialog.open) return;
      dialog.ntrDirty = false;
    },
    // The ids of the open popups holding work, space-separated, for the
    // live tick (northtown_app's ntrLiveTick): a screen updating in place
    // waits while one of its own popups holds typing.
    dirtyOpen: function () {
      var open = document.querySelectorAll('dialog[open]');
      var ids = [];
      for (var i = 0; i < open.length; i++) {
        if (open[i].id && dirty(open[i])) ids.push(open[i].id);
      }
      return ids.join(' ');
    },
    // modal_dialog::mark_clean(): what was typed has been used.
    clean: function (id) {
      var dialog = byId(id);
      if (!dialog) return;
      forget(dialog);
      hideQuestion(dialog);
    },
  };
})();
