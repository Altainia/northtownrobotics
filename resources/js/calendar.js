// A student record's calendar (src/attendance/year_calendar.cpp): each square
// for a day in the record's day list is a link to the record's /days path,
// anchored to that day. Followed as a page load — without JavaScript, or into
// a new tab — the server draws the list open and the browser lands on the day.
//
// With JavaScript the day is already on this page, inside "Show each day"
// (a <details>): this opens the list if it is closed, brings the day into
// view and moves focus to it, with no page load and no server round trip.
// A modified click (new tab, new window) is left to the browser.
//
// Loaded by student_record_view.cpp via WApplication::require(), once per
// session however many times the record is drawn.
(function () {
  document.addEventListener('click', function (event) {
    if (event.defaultPrevented || event.button !== 0) return;
    if (event.metaKey || event.ctrlKey || event.shiftKey || event.altKey) return;
    var link = event.target.closest && event.target.closest('a.cal-square');
    if (!link || !link.hash) return;
    var target = document.getElementById(decodeURIComponent(link.hash.slice(1)));
    if (!target) return;
    event.preventDefault();
    var list = target.closest('details');
    if (list) list.open = true;
    target.scrollIntoView({ block: 'start' });
    target.focus({ preventScroll: true });
  });
})();
