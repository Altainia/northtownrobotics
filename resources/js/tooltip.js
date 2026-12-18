// Escape dismisses a tooltip (an icon control's, an external link's, a calendar square's)
// without moving focus (WCAG 1.4.13). A help button's bubble (ui::add_help_button,
// [data-help-button]) is also pinned open by a press and placed inside the
// viewport while shown: see the second half of this file.
//
// The tooltip itself is CSS (resources/scss/_icons.scss): shown on :hover and
// :focus-visible, so it works with JavaScript disabled. This adds the one thing
// CSS cannot do — remember that the person asked it to go away — by setting
// data-tooltip-dismissed on the control, which the stylesheet's :not() honours.
// The next visit shows the tooltip again: the attribute is removed once the
// control is neither focused nor hovered. No server round trip.
//
// Loaded by src/widgets/icons.hpp (external_links.cpp included, through it)
// via WApplication::require(), which loads a given URL once per session
// however many controls ask for it.
(function () {
  // A .tooltip-holder (ui::add_tooltip_beside) holds a control and, beside it,
  // the tooltip: the holder is what is hovered, and the focus is within it.
  var SELECTOR =
    '.icon-button, .icon-link, .external-link, .tooltip-link, .tooltip-group, .hover-tooltip, .tooltip-holder';

  // Every control whose tooltip is on screen right now. Asking the stylesheet
  // rather than guessing from focus matters: a mouse click focuses a button
  // without :focus-visible, so "the focused control" can be one whose tooltip
  // is hidden while another control's, under the pointer, is the one showing.
  function showing() {
    var found = [];
    var controls = document.querySelectorAll(SELECTOR);
    for (var i = 0; i < controls.length; ++i) {
      var tip = controls[i].querySelector('.icon-tooltip');
      if (tip && getComputedStyle(tip).display !== 'none') found.push(controls[i]);
    }
    return found;
  }

  // Bound to both blur and mouseleave, but it only restores the tooltip once
  // the person has left the control both ways: otherwise a pointer passing
  // over and off a still-focused control would undo a keyboard dismissal.
  function restore(event) {
    var control = event.currentTarget;
    // On blur, activeElement is already the next element (or body); on
    // mouseleave, :hover is already false.
    if (control.matches(':hover') || control.contains(document.activeElement)) return;
    control.removeAttribute('data-tooltip-dismissed');
    control.removeEventListener('blur', restore);
    control.removeEventListener('focusout', restore);
    control.removeEventListener('mouseleave', restore);
  }

  // Keeps a shown tooltip inside the viewport. The stylesheet centres it on its
  // control, which is right almost everywhere, but CSS cannot know where on the
  // screen the control sits: a short link at the edge of a column with a 32px
  // gutter (/sponsors at 769px) put half a centred tooltip off the screen. So
  // once the tooltip is showing, measure it and nudge it back in by margin-left,
  // which composes with the stylesheet's transform. Without JavaScript the CSS
  // placement stands, and narrow screens anchor to the whole paragraph there.
  var EDGE = 8;
  function clamp(event) {
    var control = event.target.closest && event.target.closest(SELECTOR);
    if (!control || control.matches(PLACED)) return;
    var tip = control.querySelector('.icon-tooltip');
    if (!tip) return;
    tip.style.marginLeft = '';
    if (getComputedStyle(tip).display === 'none') return;
    var rect = tip.getBoundingClientRect();
    var width = document.documentElement.clientWidth;
    var shift = 0;
    if (rect.left < EDGE) shift = EDGE - rect.left;
    else if (rect.right > width - EDGE) shift = width - EDGE - rect.right;
    if (shift) tip.style.marginLeft = shift + 'px';
  }
  document.addEventListener('mouseover', function (event) {
    clamp(event);
    placeFrom(event);
  });
  document.addEventListener('focusin', function (event) {
    clamp(event);
    placeFrom(event);
  });

  function dismiss(control) {
    control.setAttribute('data-tooltip-dismissed', '');
    control.addEventListener('blur', restore);
    // A slot is never focused itself: its card is, within it.
    control.addEventListener('focusout', restore);
    control.addEventListener('mouseleave', restore);
  }

  document.addEventListener('keydown', function (event) {
    if (event.key !== 'Escape') return;
    var controls = showing();
    for (var i = 0; i < controls.length; ++i) dismiss(controls[i]);
  });

  // ---- Help buttons ----------------------------------------------------
  //
  // A press (a click or a tap: a phone can neither hover nor focus-visible)
  // pins the bubble open, aria-expanded="true", which the stylesheet shows.
  // It closes on the button pressed again, Escape, a press anywhere else, or
  // another help button opening. Closing also dismisses the hover and focus
  // bubble until the pointer and the focus have left, so a tap's sticky
  // :hover cannot keep it on screen. No server round trip: the words are in
  // the page already.
  //
  // While pinned the button is data-closes-first, as mention_suggest.js marks
  // its list, so dialog.js leaves a popup holding it open for a press on the
  // backdrop, and this Escape (prevented, in the window's capture phase, before
  // dialog.js's own) closes only the bubble.
  var HELP = '[data-help-button]';
  var pinned = null;

  // Every icon control's tooltip (an icon button's, an icon link's; a help
  // button is an icon button) is placed by place(), below, position: fixed
  // in the viewport, rather than by the stylesheet alone: an icon control
  // sits in a scrolling box (a table's .scroll-region: the Pages list's and
  // Documents' grips and Move arrows, Accounts' Set up) as often as not, and
  // the box clipped a tooltip that ran past its edge, or cut it off below
  // its last row. Without JavaScript the stylesheet's placement stands.
  // Of the tooltips that are not an icon control's, only the two charts'
  // bars (Team by day's, .chart-frame; the lettering chart's) are placed:
  // the year calendar's squares are .tooltip-link too and keep the
  // stylesheet's placement.
  var PLACED = '.icon-button, .icon-link, .chart-frame .tooltip-link, .lettering-chart-block .tooltip-holder';

  function pin(button) {
    if (pinned && pinned !== button) unpin();
    pinned = button;
    button.removeAttribute('data-tooltip-dismissed');
    button.setAttribute('aria-expanded', 'true');
    button.setAttribute('data-closes-first', '');
    place(button);
  }

  // `later`: for a press outside, whose own pointerdown dialog.js has yet to
  // see. The mark stays until that has, so a press on a popup's backdrop
  // closes the bubble and not the popup.
  function unpin(later) {
    var button = pinned;
    if (!button) return;
    pinned = null;
    button.setAttribute('aria-expanded', 'false');
    if (later) {
      setTimeout(function () {
        if (pinned !== button) button.removeAttribute('data-closes-first');
      }, 0);
    } else {
      button.removeAttribute('data-closes-first');
    }
    dismiss(button);
  }

  document.addEventListener('click', function (event) {
    var button = event.target.closest && event.target.closest(HELP);
    if (!button) return;
    // A press inside the bubble (a finger scrolling a held one) is the
    // bubble's: only the button itself opens and closes it.
    var tip = button.querySelector('.icon-tooltip');
    if (tip && tip.contains(event.target)) return;
    if (pinned === button) unpin();
    else pin(button);
  });

  // Keyboard focus leaving the pinned button for anywhere but the bubble
  // closes it too, so a bubble nobody can see the button of is never left
  // swallowing the next Escape. (Escape while the button has focus is the
  // capture-phase handler below.)
  document.addEventListener('focusout', function (event) {
    if (!pinned || event.target !== pinned) return;
    var next = event.relatedTarget;
    if (next && pinned.contains(next)) return;
    unpin(true);
  });

  // A press anywhere but the pinned button closes it (a press on the button
  // is its click's to answer, and one inside its bubble is the bubble's,
  // which keeps it open). Capture, so a handler that stops the event
  // cannot keep the bubble open.
  document.addEventListener(
    'pointerdown',
    function (event) {
      if (pinned && !pinned.contains(event.target)) unpin(true);
    },
    true,
  );

  window.addEventListener(
    'keydown',
    function (event) {
      if (!pinned || (event.key !== 'Escape' && event.key !== 'Esc')) return;
      event.preventDefault();
      unpin();
    },
    true,
  );

  // Where a bubble `height` tall goes up and down a viewport `viewHeight`
  // tall, for a button from `ownTop` to `ownBottom`: {top, maxHeight}. Below
  // the button when it fits, else above it when it fits there (maxHeight
  // null: its own height). When it fits neither, on the side with more room,
  // held EDGE pixels inside the viewport, and maxHeight the room left there:
  // the bubble then scrolls (a landscape phone, a long help text), never held
  // shorter than `floor` (three lines; the bubble's own height if less), so
  // a viewport with almost no room left still shows some words. Pure:
  // tests/js/test_tooltip_place.mjs.
  var GAP = 4;
  function vertical(ownTop, ownBottom, height, viewHeight, floor) {
    var below = ownBottom + GAP;
    var roomBelow = viewHeight - EDGE - below;
    var roomAbove = ownTop - GAP - EDGE;
    if (height <= roomBelow) return { top: below, maxHeight: null };
    if (height <= roomAbove) return { top: ownTop - GAP - height, maxHeight: null };
    var top = roomBelow >= roomAbove ? below : EDGE;
    var room = roomBelow >= roomAbove ? roomBelow : roomAbove;
    top = Math.max(EDGE, Math.min(top, viewHeight - EDGE));
    room = Math.max(0, Math.min(room, viewHeight - EDGE - top));
    room = Math.max(room, Math.min(height, floor || 0));
    return { top: top, maxHeight: room };
  }
  window.ntrTooltipPlace = { vertical: vertical };

  // The tooltip (a help bubble, or any icon control's: PLACED, above) is
  // placed position: fixed under the button (above it when
  // there is no room below; see vertical() for when neither has room),
  // centred on it and held EDGE pixels inside the viewport, so a scrolling
  // box (the Accounts table's region) neither clips it nor scrolls because
  // of it. Fixed is measured from the viewport only when no ancestor makes a
  // containing block of its own (a popup's body is a size container, which
  // does), so the bubble is first put at 0, 0 and the offset that lands it
  // at is taken away. A bubble held to a max-height scrolls, with no tab stop
  // of its own: its words are also in the field's aria-describedby.
  function place(button) {
    var tip = button.querySelector('.icon-tooltip');
    if (!tip || getComputedStyle(tip).display === 'none') return;
    tip.style.position = 'fixed';
    tip.style.transform = 'none';
    tip.style.marginLeft = '';
    tip.style.maxHeight = '';
    tip.style.overflowY = '';
    tip.style.pointerEvents = '';
    // Only left and top place it: a stylesheet's right or bottom (the bell's
    // and the mail icon's no-JavaScript rule) would otherwise stretch a fixed
    // tooltip to the viewport's edge.
    tip.style.right = 'auto';
    tip.style.bottom = 'auto';
    tip.style.left = '0px';
    tip.style.top = '0px';
    var origin = tip.getBoundingClientRect();
    var own = button.getBoundingClientRect();
    var width = document.documentElement.clientWidth;
    var height = document.documentElement.clientHeight;
    var left = own.left + own.width / 2 - origin.width / 2;
    left = Math.max(EDGE, Math.min(left, width - EDGE - origin.width));
    var at = vertical(own.top, own.bottom, origin.height, height, 3 * lineHeight(tip));
    if (at.maxHeight !== null) {
      tip.style.maxHeight = at.maxHeight + 'px';
      tip.style.overflowY = 'auto';
      // Else a finger or a wheel over it could not scroll it (the
      // stylesheet's tooltips take no pointer events).
      tip.style.pointerEvents = 'auto';
    }
    tip.style.left = left - origin.left + 'px';
    tip.style.top = at.top - origin.top + 'px';
  }

  // One line of the bubble's text, in pixels ("normal" is about 1.2 em).
  function lineHeight(tip) {
    var style = getComputedStyle(tip);
    var line = parseFloat(style.lineHeight);
    return isNaN(line) ? 1.2 * (parseFloat(style.fontSize) || 16) : line;
  }

  function placeFrom(event) {
    var control = event.target.closest && event.target.closest(PLACED);
    if (control) place(control);
  }

  // Scrolling or resizing moves the control, so a tooltip on screen follows
  // it. Only the controls that can be showing one are asked.
  var SHOWN =
    '.icon-button:is(:hover, :focus-visible), .icon-link:is(:hover, :focus-visible), ' +
    '.chart-frame .tooltip-link:is(:hover, :focus-visible), ' +
    '.lettering-chart-block .tooltip-holder:is(:hover, :focus-within), ' +
    '[data-help-button][aria-expanded="true"]';
  window.ntrTooltip = { PLACED: PLACED, SHOWN: SHOWN };
  function placeShown() {
    var controls = document.querySelectorAll(SHOWN);
    for (var i = 0; i < controls.length; ++i) place(controls[i]);
  }
  window.addEventListener('scroll', placeShown, { capture: true, passive: true });
  window.addEventListener('resize', placeShown);
  // A key can show a tooltip with no focusin: a control a script focused
  // becomes :focus-visible at the next key press.
  document.addEventListener('keyup', placeShown);
})();
