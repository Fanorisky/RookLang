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

- Version labels and download links come from `.vitepress/theme/release.mjs`. Change that file when a release is published.
- The programs on the home, tour and games pages live in `samples/`. Each `.out` file holds real output. Run `ROOK_BIN=/path/to/rook npm run samples` to check them, and add `-- --update` to record new output. `square.rook` needs the Castrel SDK, so the check skips it.
- The Packages page reads `registry/index.json`. Preparation also writes that file to `public/registry/` and to `public/registry.git`, a static Git repository that `rook search` and `rook add` fetch.
- `public/play/moonkeep/` is a Castrel web build of Moonkeep. To rebuild it, run `web/build.sh examples/moonkeep` in CastrelEngine with Emscripten active and copy `index.js`, `index.wasm` and `index.data`. Keep the `index.html` here, which replaces the engine's own page.

## Publish

In the repository settings, open **Pages**, then set **Build and deployment / Source** to **GitHub Actions**. Merge the documentation workflow into `main` or run it manually on `main`. The workflow builds the site and deploys the Pages artifact. Pull requests only build the site.

The default URL is `https://fanorisky.github.io/RookLang/`.
