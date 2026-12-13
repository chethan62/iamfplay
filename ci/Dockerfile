# CI image for iamfplay: everything `apt-get install` used to fetch on every run.
FROM ubuntu:26.04

# Without a UTF-8 locale, cmake's tar extraction dies on non-ASCII paths in
# the flac tarball ("Pathname can't be converted from UTF-8 to current locale").
ENV LANG=C.UTF-8

RUN apt-get update && apt-get install -y --no-install-recommends \
      ca-certificates git cmake ninja-build pkg-config gcc g++ \
      libpipewire-0.3-dev libopus-dev libflac-dev libexpat1-dev libeigen3-dev \
      python3-numpy python3-soundfile \
    && rm -rf /var/lib/apt/lists/*
