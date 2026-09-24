# skymp-wire

The network edge of skymp-parity, in Rust. Decisions: ADR-010, ADR-011,
ADR-012.

Status: skeleton. `cargo check` is the first M0 task; expect the placeholder
versions in Cargo.toml to need pinning and the renet API calls to need
checking against the pinned docs before anything compiles.

Licensing: these crates are MIT on their own. wire-bridge builds into
skymp5-server (AGPLv3) and wire-client-ffi loads into skymp5-client (GPLv3),
so the combined works carry those licenses. See ADR-014.
