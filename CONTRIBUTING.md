<!-- SPDX-License-Identifier: MPL-2.0 -->
# Contributing to og-sim-session

## License

This project is licensed under the Mozilla Public License 2.0. By contributing you agree that your contributions are licensed under the same terms — inbound = outbound MPL 2.0. You retain copyright ownership of your contributions.

DCO sign-off (`Signed-off-by:` line in commit messages) is appreciated but not enforced.

## Pull requests

- Open an issue first for non-trivial changes so we can align on approach before you invest time writing code.
- Keep PRs focused: one logical change per PR.
- Ensure the tests under `og-sim-net/tests/` and `og-sim-session/tests/` pass before submitting. They build through the host project's low-level-test target or through the CMake projects (README.md, "Build").
- Add `// SPDX-License-Identifier: MPL-2.0` to any new source files you author (`#` for CMake files, `<!-- -->` for Markdown).

## Issues

Please include a minimal reproduction and the platform/compiler version when reporting bugs.
