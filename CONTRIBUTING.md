# Contributing

Bug reports, results from untested platforms, and code are all welcome.

## Useful things to do

- Try a platform marked as untested in the [README](README.md#platforms) and report how far you get, including failures.
- Pick an [open issue](https://github.com/thedavidweng/warzone-mobile-recomp/issues).
- Name functions in the [symbol table](docs/reverse-engineering.md).

For a large change, open an issue first so we can agree on the approach.

## Rules

- **No game files.** Never commit or attach APKs, game libraries, assets, generated C, or built programs. Profiles (`.profdata`) count too.
- **Write your own code.** Do not paste output from a decompiler, and do not copy code from a project unless its license is compatible with the GPL. Say where it came from.
- **Keep versions separate.** Addresses, hooks and patches go in `targets/<version>/`. `recompiler/` and `runtime/` must not mention a game version's files. [Architecture](docs/architecture.md) explains the split.
- **Remove private data** from logs and screenshots. `tools/scrub_log.py` handles logs. Check pictures for account and device names.

## Set up and test

Install [mise](https://mise.jdx.dev), then:

```sh
mise install
mise run gate
```

The gate runs the linters and the integration tests. It needs no game files. Run it before every push; CI runs the same checks.

The tests do not start the game. If your change affects the game, build it, play it, and say in the pull request what you tried and on which system.

After you change a `target.json` or the files it lists, run `python3 tools/gen_target_matrix.py`.

## Pull requests

- Branch from `main` and keep each pull request to one topic.
- Use a [Conventional Commits](https://www.conventionalcommits.org) title, such as `fix(runtime): keep audio running after sleep`. Releases and the changelog are generated from it.
- Add a picture if the change is visible in the game.

## License

By contributing, you agree to license your work under the [GPL-3.0-or-later](LICENSE). [NOTICE.md](NOTICE.md) explains which parts of the repository have other terms.
