FROM debian:trixie-slim AS toolchain
RUN apt-get update \
    && apt-get install -y --no-install-recommends build-essential \
    && rm -rf /var/lib/apt/lists/*
WORKDIR /build

FROM toolchain AS server-build
RUN apt-get update \
    && apt-get install -y --no-install-recommends libssl-dev \
    && rm -rf /var/lib/apt/lists/*
COPY Makefile .
COPY src/ src/
RUN make -j"$(nproc)" server

FROM toolchain AS client-build
RUN apt-get update \
    && apt-get install -y --no-install-recommends qtbase5-dev qtdeclarative5-dev \
    && rm -rf /var/lib/apt/lists/*
COPY Makefile .
COPY src/ src/
RUN QT_SELECT=qt5 make -j"$(nproc)" client

FROM debian:trixie-slim AS server
RUN apt-get update \
    && apt-get install -y --no-install-recommends libssl3t64 tzdata \
    && rm -rf /var/lib/apt/lists/*
WORKDIR /app
COPY --from=server-build /build/server .
COPY server.conf .
RUN install -d -o nobody -g nogroup data logs
USER nobody:nogroup
EXPOSE 5500/tcp
ENTRYPOINT ["./server"]

FROM debian:trixie-slim AS client
RUN apt-get update \
    && apt-get install -y --no-install-recommends \
        fonts-dejavu-core qml-module-qtquick2 qml-module-qtquick-controls2 \
        qml-module-qtquick-layouts qml-module-qtquick-window2 \
    && rm -rf /var/lib/apt/lists/*
COPY --from=client-build /build/build/client/client /usr/local/bin/client
USER nobody:nogroup
ENTRYPOINT ["/usr/local/bin/client"]
