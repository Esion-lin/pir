# Build from the repository root with -f experiment/network/Dockerfile.
# The resulting -march=native binaries target the build machine.
FROM alpine:3.23.8 AS builder
ARG APK_MIRROR=https://dl-cdn.alpinelinux.org/alpine
RUN sed -i "s|https://dl-cdn.alpinelinux.org/alpine|$APK_MIRROR|g" /etc/apk/repositories && \
    apk add --no-cache bash ca-certificates git curl go g++ clang openssl-dev linux-headers \
        cmake coreutils tar findutils
ENV GOMAXPROCS=2
WORKDIR /src
COPY experiment/*.hpp ./
COPY experiment/network/*.sh experiment/network/*.go experiment/network/*.cpp experiment/network/*.cmake ./network/
RUN sed -i 's/\r$//' network/* && bash network/build.sh /build && \
    mkdir /runner && cp /build/direct /build/colombo /build/tapir /build/dpf /runner/ && \
    cd /runner && { cat /etc/alpine-release; go version; g++ --version | head -1; \
    clang++ --version | head -1; sha256sum direct dpf tapir colombo; } > toolchain.txt

FROM alpine:3.23.8
ARG APK_MIRROR=https://dl-cdn.alpinelinux.org/alpine
RUN sed -i "s|https://dl-cdn.alpinelinux.org/alpine|$APK_MIRROR|g" /etc/apk/repositories && \
    apk add --no-cache iproute2 iproute2-tc iputils-ping ethtool iperf3 libstdc++ libcrypto3 libssl3 coreutils
WORKDIR /opt/pir
COPY --from=builder /runner/ ./
RUN tail -n 4 toolchain.txt | sha256sum -c - && tc -V
ENV LC_ALL=C GOMAXPROCS=1
CMD ["sleep","infinity"]
