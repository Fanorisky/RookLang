# Rook documentation site

The site uses VitePress, the same documentation stack as Castrel Engine. Preparation copies the language manuals, SDK notes and changelog from the repository. Generated pages are ignored by Git.

## Local development

Requires Node.js 22 and npm.

```sh
cd website
npm ci
npm run dev
```

Run `npm run build` to validate the production site. The default deployment base is `/RookLang/`. Set `ROOK_SITE_BASE=/` for a root-domain build.

## Content

- Set `published` in `.vitepress/theme/release.mjs` to `false` while the SDK is a draft. The site then directs visitors to the playground and the recursive Git build. After verifying that the release, both SDK archives, the source archive and checksums are public, update the version and sizes and set `published` to `true`. Rebuild the site and run `node scripts/check-site.mjs` to check the selected mode.
- The programs on the site live in `samples/`. Each `.out` file holds real output. Run `ROOK_BIN=/path/to/rook npm run samples` to check them, and add `-- --update` to record new output. The check only compiles `release.rk`, and skips `ledger/`, which needs `--trust-plugins` and a C compiler. Record those two by hand.
- The manuals come from `docs/`, and `.vitepress/theme/manuals.mjs` puts them into the menu. `docs/library.md` is written by `tools/library-reference.py`. After a build, `node scripts/check-docs.mjs` tests that every manual is in the menu and that all links work.
- The Packages page reads `registry/index.json`. Preparation also writes that file to `public/registry/` and to `public/registry.git`, a static Git repository that `rook search` and `rook add` fetch.
- `public/playground/` holds the Rook compiler and CastleVM as WebAssembly. Rebuild `rook.js` and `rook.wasm` with `playground/build.sh` in a recursive checkout with Emscripten active. Do this when the language or standard library changes. `worker.js` runs programs and answers the editor of the Playground.
- After a build, `node scripts/check-site.mjs` uses the menus, the manuals and the Playground in Chromium through Playwright. `PLAYWRIGHT_PATH` names the package when it is not installed here.

## Publish

In the repository settings, open **Pages**, then set **Build and deployment / Source** to **GitHub Actions**. Merge the documentation workflow into `main` or run it manually on `main`. The workflow builds the site and deploys the Pages artifact. Pull requests only build the site.

The default URL is `https://fanorisky.github.io/RookLang/`.
