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

## Publish

In the repository settings, open **Pages**, then set **Build and deployment / Source** to **GitHub Actions**. Merge the documentation workflow into `main` or run it manually on `main`. The workflow builds the site and deploys the Pages artifact. Pull requests only build the site.

The default URL is `https://fanorisky.github.io/RookLang/`.
