# Rust CI image for skymp-wire (ADR-015, ADR-016). Built by the fork's
# pipeline on the CI host's own Docker daemon; later jobs use it as their image.
# Stable for the crates, nightly for cargo-fuzz, the three CLIs the gates need.
# The base comes from the CI host's own registry, not Docker Hub, so a
# pipeline does not depend on the outside world's DNS (four hours
# without it failed every pipeline at this line). Docker Hub's rust:1-bookworm
# was copied there; to move
# to a newer Rust, on the CI host: docker pull rust:1-bookworm, docker tag it
# with the name the FROM line below gives, docker push.
# The base names its toolchain by version (rustup-init --default-toolchain
# 1.xx.y), and skymp-wire/rust-toolchain.toml asks for the channel "stable",
# so every job had rustup install "stable" at its start, a full toolchain
# download through the outside world's DNS (the estate's resolver
# down, wire-test and difftest-build red in 25 s at channel-rust-stable.toml,
# the nightly jobs green since nightly is baked). The channel is installed here
# by name, with the components the toolchain file lists, and made the default,
# so a job never reaches for static.rust-lang.org; the base's version-named
# toolchain goes, the image carrying one stable and one nightly.
FROM docker.io/library/rust:1-bookworm
RUN old="$(rustup default | cut -d' ' -f1)" \
 && rustup toolchain install stable --component clippy --component rustfmt \
 && rustup default stable \
 && rustup toolchain uninstall "$old" \
 && rustup toolchain install nightly --profile minimal \
 && cargo install --locked cargo-deny cargo-fuzz cbindgen \
 && rm -rf /usr/local/cargo/registry
