# Deployment stub. Modeled on altinf's, not wired to a host — the cutover
# happens when the site is ready to take over the domain.
FROM ubuntu:24.04 AS build

RUN apt-get update && apt-get install -y --no-install-recommends \
      build-essential cmake pkg-config git \
      libboost-all-dev libssl-dev libsqlite3-dev libcmark-dev \
      ca-certificates curl \
    && rm -rf /var/lib/apt/lists/*

# Dart Sass is not packaged; fetch the release binary.
ARG SASS_VERSION=1.99.0
RUN curl -fsSL "https://github.com/sass/dart-sass/releases/download/${SASS_VERSION}/dart-sass-${SASS_VERSION}-linux-x64.tar.gz" \
      | tar -xz -C /opt \
    && ln -s /opt/dart-sass/sass /usr/local/bin/sass

# Wt is built from source: Ubuntu's packaged version lags 4.13. Installed to
# the default prefix (/usr/local), which is also where its own resources
# (themes, the CSS3-transitions stylesheet) land, under share/Wt/resources —
# copied into the runtime image below at COPY --from=build time, since
# WApplication requests them on every page load regardless of which prefix
# this site's own /resources page uses (see wt_config.template.xml, CMakeLists.txt).
ARG WT_VERSION=4.13.1
RUN git clone --depth 1 --branch "${WT_VERSION}" https://github.com/emweb/wt.git /tmp/wt \
    && cmake -S /tmp/wt -B /tmp/wt/build \
         -DCMAKE_BUILD_TYPE=Release -DBUILD_EXAMPLES=OFF -DENABLE_QT4=OFF -DENABLE_QT5=OFF \
    && cmake --build /tmp/wt/build -j"$(nproc)" \
    && cmake --install /tmp/wt/build \
    && rm -rf /tmp/wt

WORKDIR /src
COPY . .
RUN cmake -S . -B build -DCMAKE_BUILD_TYPE=Release \
    && cmake --build build -j"$(nproc)"

FROM ubuntu:24.04

RUN apt-get update && apt-get install -y --no-install-recommends \
      libboost-thread1.83.0 libboost-program-options1.83.0 libboost-filesystem1.83.0 \
      libssl3 libsqlite3-0 libcmark0.30.2 ca-certificates \
    && rm -rf /var/lib/apt/lists/*

COPY --from=build /usr/local/lib/libwt*.so* /usr/local/lib/
RUN ldconfig

WORKDIR /app
COPY --from=build /src/build/northtown        /app/northtown
COPY --from=build /src/build/resources        /app/resources
COPY --from=build /src/content                /app/content
COPY --from=build /src/wt_config.template.xml /app/wt_config.xml

# WApplication unconditionally requests Wt's own resources (theme stylesheets,
# the CSS3-transitions detection stylesheet) at the "wt-resources/" prefix —
# wt_config.xml moves Wt's reserved prefix there to free up the real
# /resources page. CMakeLists.txt populates build/resources/wt-resources/ the
# same way for local dev; without this the deployed image 404s that
# stylesheet on every single page.
COPY --from=build /usr/local/share/Wt/resources /app/resources/wt-resources

# The media store is a mounted volume: it is never baked into the image and
# never committed, because it holds student photographs.
VOLUME ["/app/media", "/app/data"]

EXPOSE 8080

CMD ["/app/northtown", \
     "--approot", "/app/data", \
     "--docroot", "/app/resources;/css,/js,/fonts,/wt-resources", \
     "--media-dir", "/app/media", \
     "--http-address", "0.0.0.0", \
     "--http-port", "8080", \
     "--config", "/app/wt_config.xml"]
