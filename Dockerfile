# Deployment stub. Modeled on altinf's, not wired to a host — the cutover
# happens when the site is ready to take over the domain.
FROM ubuntu:24.04 AS build

RUN apt-get update && apt-get install -y --no-install-recommends \
      build-essential g++-14 cmake pkg-config git \
      libboost-all-dev libssl-dev libsqlite3-dev libcmark-dev libxml2-dev libvips-dev \
      ca-certificates curl \
    && rm -rf /var/lib/apt/lists/*

# GCC 14, not 24.04's default GCC 13: the site uses C++23 library features
# GCC 13 lacks (std::ranges::to, in tasks/board_view.cpp), and with 13 the
# image stops building while every host build stays green. Both Wt and the
# site build with it, so one compiler produces every object in the binary.
# The runtime stage needs nothing extra: 24.04's libstdc++6 is GCC 14's.
ENV CC=gcc-14 CXX=g++-14

# Dart Sass is not packaged; fetch the release binary.
ARG SASS_VERSION=1.99.0
RUN curl -fsSL "https://github.com/sass/dart-sass/releases/download/${SASS_VERSION}/dart-sass-${SASS_VERSION}-linux-x64.tar.gz" \
      | tar -xz -C /opt \
    && ln -s /opt/dart-sass/sass /usr/local/bin/sass

# Wt is built from source: Ubuntu's packaged version lags 4.15. Installed to
# the default prefix (/usr/local), which is also where its own resources
# (themes, the CSS3-transitions stylesheet) land, under share/Wt/resources —
# copied into the runtime image below at COPY --from=build time, since
# WApplication requests them on every page load regardless of which prefix
# this site's own /resources page uses (see wt_config.template.xml, CMakeLists.txt).
ARG WT_VERSION=4.15.0
RUN git clone --depth 1 --branch "${WT_VERSION}" https://github.com/emweb/wt.git /tmp/wt \
    && cmake -S /tmp/wt -B /tmp/wt/build \
         -DCMAKE_BUILD_TYPE=Release -DBUILD_EXAMPLES=OFF -DENABLE_QT4=OFF -DENABLE_QT5=OFF \
    && cmake --build /tmp/wt/build -j"$(nproc)" \
    && cmake --install /tmp/wt/build \
    && rm -rf /tmp/wt

WORKDIR /src
# .dockerignore is what keeps this honest — without it this line copies the
# host's build/ tree (whose CMakeCache.txt records host paths, which cmake
# below then refuses) and, worse, the media/ store of student photographs.
COPY . .
# NORTHTOWN_BUILD_TESTS=OFF: the image needs the binary, not the sixty test
# executables — and with it ON, configure clones Catch2 from GitHub, because
# Ubuntu packages no Catch2 3.
#
# The DEFAULT target, deliberately, not --target northtown: copy_resources and
# copy_wt_resources are `ALL` targets that depend ON northtown (they run after
# it), so building northtown alone leaves build/resources empty and the
# runtime stage's COPY of it fails much later, for a reason that looks nothing
# like its cause. With tests off, the default target is exactly the binary,
# the compiled SCSS, and those two copies.
RUN cmake -S . -B build -DCMAKE_BUILD_TYPE=Release -DNORTHTOWN_BUILD_TESTS=OFF \
    && cmake --build build -j"$(nproc)"

FROM ubuntu:24.04

# gosu drops privilege in the entrypoint. su/sudo are the wrong tools here:
# both fork, so the app would not be pid 1 and would stop receiving the
# signals docker sends it. gosu execs, keeping the app as pid 1.
# libxml2 is the SVG cleaner's parser (src/media/svg_clean.cpp): 2.9 on 24.04,
# which is why that file uses nothing newer than 2.9's API.
# libvips42t64 resizes uploaded photographs (src/media/image_shrink.cpp): 8.15 on
# 24.04, which is why that file uses nothing newer than 8.15's API.
# tzdata is the zone database std::chrono::locate_zone reads: without it
# NORTHTOWN_TIMEZONE names nothing, attendance refuses to run, and the digests
# cannot find their zone either (attendance spec §3).
RUN apt-get update && DEBIAN_FRONTEND=noninteractive apt-get install -y --no-install-recommends \
      libboost-thread1.83.0 libboost-program-options1.83.0 libboost-filesystem1.83.0 \
      libssl3t64 libsqlite3-0 libcmark0.30.2 libxml2 libvips42t64 tzdata ca-certificates gosu \
    && rm -rf /var/lib/apt/lists/*

# The fallback identity, used ONLY when the approot is owned by root — a
# docker-managed volume rather than a bind mount. With a bind mount the
# entrypoint takes the uid from the mount instead, so the files the app
# writes come back owned by whoever owns the host directory. See
# docker-entrypoint.sh for the whole reasoning.
RUN groupadd -g 10001 northtown && useradd -u 10001 -g 10001 -M -s /usr/sbin/nologin northtown

COPY --from=build /usr/local/lib/libwt*.so* /usr/local/lib/
RUN ldconfig

WORKDIR /app
COPY --from=build /src/build/northtown        /app/northtown
COPY --from=build /src/build/resources        /app/resources
# NOT /app/wt_config.xml, and for the same reason content/ is not baked in
# place below: a file inside the image can only be changed by rebuilding the
# image, which defeats the point of having a configuration file at all. This
# is the pristine copy the entrypoint seeds into the data volume, where an
# operator can edit it and have the edit survive a restart. It can also carry
# the SMTP settings, credentials included — see mail::prefer_environment.
COPY --from=build /src/wt_config.template.xml /app/wt_config-seed.xml

# NOT /app/content, and not /app/data/content either. The app reads fixtures
# from <approot>/content, and the approot is a VOLUME — anything baked there
# vanishes under a bind mount. This is the pristine copy the entrypoint seeds
# from; see docker-entrypoint.sh for the whole reasoning.
COPY --from=build /src/content                /app/content-seed
COPY docker-entrypoint.sh                     /app/docker-entrypoint.sh

# WApplication unconditionally requests Wt's own resources (theme stylesheets,
# the CSS3-transitions detection stylesheet) at the "wt-resources/" prefix —
# wt_config.xml moves Wt's reserved prefix there to free up the real
# /resources page. CMakeLists.txt populates build/resources/wt-resources/ the
# same way for local dev; without this the deployed image 404s that
# stylesheet on every single page.
COPY --from=build /usr/local/share/Wt/resources /app/resources/wt-resources

# The media store is a mounted volume: it is never baked into the image and
# never committed, because it holds student photographs.
# No USER directive, deliberately. The entrypoint needs root for exactly two
# things — reading the mount's ownership and chowning a freshly-created empty
# volume — and then execs gosu to drop to an unprivileged uid before the app
# starts. An operator who passes --user overrides all of that and the
# entrypoint steps aside; see docker-entrypoint.sh.
VOLUME ["/app/media", "/app/data"]

EXPOSE 8080

ENTRYPOINT ["/app/docker-entrypoint.sh"]

CMD ["/app/northtown", \
     "--approot", "/app/data", \
     "--docroot", "/app/resources;/css,/js,/fonts,/wt-resources", \
     "--media-dir", "/app/media", \
     "--http-address", "0.0.0.0", \
     "--http-port", "8080", \
     "--config", "/app/data/wt_config.xml"]
