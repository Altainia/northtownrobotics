export interface Route {
  path: string;
  /** The page's <h1>, or null for routes expected to 404. */
  heading: string | null;
  /** Published pages are reachable and appear in the nav. */
  published: boolean;
  /** Present in the main navigation. Robot pages are reachable but unlisted. */
  inNav: boolean;
}

export const routes: Route[] = [
  { path: '/', heading: 'Northtown Robotics', published: true, inNav: true },
  { path: '/frc', heading: 'FRC', published: true, inNav: true },
  { path: '/ftc-1', heading: 'FTC', published: true, inNav: true },
  { path: '/media', heading: 'Media', published: true, inNav: true },
  { path: '/resources', heading: 'Resources', published: true, inNav: true },
  { path: '/sponsors', heading: 'Sponsors', published: true, inNav: true },
  { path: '/upcoming-events', heading: 'Upcoming Events', published: true, inNav: true },
  { path: '/members', heading: 'Members', published: true, inNav: true },

  // Ships published:false; global-setup publishes it in the test content copy
  // so the contact specs run. published/inNav here describe what the TEST
  // server renders, which is what every assertion in this suite reads. The
  // page's title must be "Contact" for the heading assertion to hold.
  { path: '/contact', heading: 'Contact', published: true, inNav: true },

  // Ship published:false; global-setup publishes them in the test content copy
  // so the tier-2 renderers they are built from are finally scanned by axe.
  // published/inNav here describe what the TEST server renders.
  { path: '/schedule', heading: 'Season Schedule', published: true, inNav: true },
  { path: '/alumni', heading: 'Alumni', published: true, inNav: true },

  // Exists only in the test content copy: galleries in every display
  // (global-setup.ts's GALLERY_PAGE), reachable by URL and out of the nav.
  { path: '/e2e-galleries', heading: 'Gallery Fixtures', published: true, inNav: false },

  // Exists only in the test content copy, and only so the unpublished gate has
  // something to gate. Do not publish it.
  { path: '/e2e-draft-gate', heading: null, published: false, inNav: false },

  // Reachable by URL, deliberately absent from the nav.
  { path: '/robots/unnamed-robot-2025', heading: 'Unnamed Robot (2025)', published: true, inNav: false },
  { path: '/robots/louis-the-xvi-v-2024', heading: 'Louis The XVI.V (2024)', published: true, inNav: false },
  { path: '/robots/win-nguyen-2023', heading: 'Win-Nguyen (2023)', published: true, inNav: false },
  { path: '/robots/ritter-critter-2022', heading: 'Ritter Critter (2022)', published: true, inNav: false },
  { path: '/robots/heckroot-copperbot-2020', heading: 'Heckroot Copperbot (2020)', published: true, inNav: false },
  { path: '/robots/tim-v2-2019', heading: 'Tim V2 (2019)', published: true, inNav: false },
  { path: '/robots/king-scott-2018', heading: 'King Scott (2018)', published: true, inNav: false },
  { path: '/robots/dennis-copperbottom-2017', heading: 'Dennis Copperbottom (2017)', published: true, inNav: false },
  { path: '/robots/tim-2016', heading: 'Tim (2016)', published: true, inNav: false },
  { path: '/robots/guido-2015', heading: 'Guido (2015)', published: true, inNav: false },
  { path: '/robots/robbie-2014', heading: 'Robbie (2014)', published: true, inNav: false },
];

/** Retired GoDaddy paths that must redirect rather than 404. */
export const legacyRedirects: Array<{ from: string; to: string }> = [
  { from: '/robbie-14', to: '/robots/robbie-2014' },
  { from: '/guido-15', to: '/robots/guido-2015' },
  { from: '/tim-16', to: '/robots/tim-2016' },
  { from: '/dennis-copperbottom-17', to: '/robots/dennis-copperbottom-2017' },
  { from: '/king-scott-18', to: '/robots/king-scott-2018' },
  { from: '/tim-v2-19-1', to: '/robots/tim-v2-2019' },
  { from: '/heckroot-copperbot-20', to: '/robots/heckroot-copperbot-2020' },
  { from: '/ritter-critter-22', to: '/robots/ritter-critter-2022' },
  { from: '/win-nguyen-23-1', to: '/robots/win-nguyen-2023' },
  { from: '/louis-the-xvi-v-24-1', to: '/robots/louis-the-xvi-v-2024' },
  { from: '/unnamed-robot-25-1', to: '/robots/unnamed-robot-2025' },
];

export const publishedRoutes = routes.filter((r) => r.published);

// Gated: every one of these 404s for a signed-out visitor, so they are NOT in
// publishedRoutes — the shared axe loop in a11y.spec.ts signs nobody in.
// tasks.spec.ts scans them with a session, populated. Kept here rather than
// only inline in that spec so the paths are declared once, the same reason
// `routes` above is.
export const taskRoutes = ['/tasks', '/tasks/timeline', '/tasks/archive', '/tasks/settings'];
