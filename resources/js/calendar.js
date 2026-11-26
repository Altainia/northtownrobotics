// A student record's calendar (src/attendance/year_calendar.cpp) and Team by
// day's chart (src/attendance/day_chart.cpp): each square or bar is a link to
// its screen's /days path, anchored to that day's place in the list or table. Followed as a page load — without JavaScript, or into
// a new tab — the server draws the list open and the browser lands on the day.
//
// With JavaScript the day is already on this page, inside "Show each day" or
// "Show the table" (a <details>): this opens the list if it is closed, brings the day into
// view and moves focus to it, with no page load and no server round trip.
// A modified click (new tab, new window) is left to the browser.
//
// Loaded by student_record_view.cpp and attendance_view.cpp via
// WApplication::require(), once per session however many times either is drawn.
(function () {
  document.addEventListener('click', function (event) {
    if (event.defaultPrevented || event.button !== 0) return;
    if (event.metaKey || event.ctrlKey || event.shiftKey || event.altKey) return;
    var link = event.target.closest && event.target.closest('a.cal-square, a.chart-bar');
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
