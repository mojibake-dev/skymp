//! natives-gen run as the program it is: `--check` passes on the committed
//! table and client file, which the dump and PexNatives.txt make, and an
//! argument it does not know is refused with its usage.

#![allow(clippy::panic)] // a test's failure message

use std::process::Command;

fn natives_gen(args: &[&str]) -> std::process::Output {
    Command::new(env!("CARGO_BIN_EXE_natives-gen"))
        .args(args)
        .output()
        .unwrap_or_else(|e| panic!("natives-gen did not start: {e}"))
}

#[test]
fn the_check_passes_on_the_committed_files() {
    let out = natives_gen(&["--check"]);
    let said = String::from_utf8_lossy(&out.stdout);
    assert!(out.status.success(), "{said}{}", String::from_utf8_lossy(&out.stderr));
    assert!(said.contains("PexNatives.txt"), "{said}");
}

#[test]
fn an_unknown_argument_is_refused_with_the_usage() {
    let out = natives_gen(&["--nope"]);
    assert!(!out.status.success());
    let said = String::from_utf8_lossy(&out.stderr);
    assert!(said.contains("[--pex <PexNatives.txt>]"), "{said}");
}
