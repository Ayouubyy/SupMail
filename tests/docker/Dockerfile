# Image Linux pour les vérifications mémoire de SupMail (ASan, UBSan, Valgrind).
# Utilisée par « make test-linux ».
FROM debian:bookworm-slim

RUN apt-get update \
 && apt-get install -y --no-install-recommends gcc libc6-dev make valgrind libc6-dbg zlib1g-dev \
 && rm -rf /var/lib/apt/lists/*

WORKDIR /src
