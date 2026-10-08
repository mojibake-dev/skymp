# Rust CI image for skymp-wire (ADR-015, ADR-016). Built by the fork's
# pipeline on the CI host's own Docker daemon; later jobs use it as their image.
# Stable for the crates, nightly for cargo-fuzz, the three CLIs the gates need.
# The base comes from the CI host's own registry, not Docker Hub, so a
# pipeline does not depend on the outside world's DNS (four hours
# without it failed every pipeline at this line). Docker Hub's rust:1-bookworm
# was copied there; to move
# to a newer Rust, on the CI host: docker pull rust:1-bookworm, docker tag it
# with the name the FROM line below gives, docker push.
FROM docker.io/library/rust:1-bookworm
RUN rustup component add clippy rustfmt \
 && rustup toolchain install nightly --profile minimal \
 && cargo install --locked cargo-deny cargo-fuzz cbindgen \
 && rm -rf /usr/local/cargo/registry
