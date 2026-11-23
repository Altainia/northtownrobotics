// Escape dismisses an icon control's tooltip without moving focus (WCAG 1.4.13).
//
// The tooltip itself is CSS (resources/scss/_icons.scss): shown on :hover and
// :focus-visible, so it works with JavaScript disabled. This adds the one thing
// CSS cannot do — remember that the person asked it to go away — by setting
// data-tooltip-dismissed on the control, which the stylesheet's :not() honours.
// The attribute is removed when that control loses focus or the pointer
// leaves it, so the next visit shows the tooltip again. No server round trip.
//
// Loaded by src/widgets/icons.hpp through WApplication::require(), which
// loads a given URL once per session however many controls ask for it.
(function () {
  var SELECTOR = '.icon-button, .icon-link';

  // The control the person is on: the focused one first, then any hovered one.
  function current() {
    var focused = document.activeElement;
    if (focused && focused.matches && focused.matches(SELECTOR)) return focused;
    var hovered = document.querySelectorAll(SELECTOR);
    for (var i = 0; i < hovered.length; ++i) {
      if (hovered[i].matches(':hover')) return hovered[i];
    }
    return null;
  }

  function restore(event) {
    var control = event.currentTarget;
    control.removeAttribute('data-tooltip-dismissed');
    control.removeEventListener('blur', restore);
    control.removeEventListener('mouseleave', restore);
  }

  document.addEventListener('keydown', function (event) {
    if (event.key !== 'Escape') return;
    var control = current();
    if (!control || control.hasAttribute('data-tooltip-dismissed')) return;
    control.setAttribute('data-tooltip-dismissed', '');
    control.addEventListener('blur', restore);
    control.addEventListener('mouseleave', restore);
  });
})();
