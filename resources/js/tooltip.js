// Escape dismisses a tooltip (an icon control's, an external link's, a calendar square's)
// without moving focus (WCAG 1.4.13).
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
  var SELECTOR = '.icon-button, .icon-link, .external-link, .tooltip-link, .tooltip-text, .tooltip-group, .hover-tooltip';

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
    if (control.matches(':hover') || document.activeElement === control) return;
    control.removeAttribute('data-tooltip-dismissed');
    control.removeEventListener('blur', restore);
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
    if (!control) return;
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
  document.addEventListener('mouseover', clamp);
  document.addEventListener('focusin', clamp);

  // On the window, in the capture phase, so it runs before a popup's own
  // Escape (dialog.js listens in the capture phase on the <dialog>) and before
  // anything inside it. Every tooltip showing is dismissed. When one of them
  // belongs to the FOCUSED control, this Escape is that tooltip's alone:
  // prevented, so the popup, the nav menu and the rest leave it alone (each
  // skips a prevented Escape) and focus stays on the control; the next Escape
  // is theirs again. A tooltip showing only because the pointer rests on its
  // control is dismissed without taking the key, or a mouse left over the
  // popup would keep Escape from closing it.
  window.addEventListener(
    'keydown',
    function (event) {
      if (event.key !== 'Escape' && event.key !== 'Esc') return;
      var controls = showing();
      var focused = document.activeElement;
      var onFocused = false;
      for (var i = 0; i < controls.length; ++i) {
        var control = controls[i];
        control.setAttribute('data-tooltip-dismissed', '');
        control.addEventListener('blur', restore);
        control.addEventListener('mouseleave', restore);
        if (focused && (control === focused || control.contains(focused))) onFocused = true;
      }
      if (onFocused) event.preventDefault();
    },
    true,
  );
})();
