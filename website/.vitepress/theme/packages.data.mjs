import { readFileSync } from 'node:fs'

export default {
  watch: ['../../../registry/index.json'],
  load([file]) {
    const packages = new Map()
    for (const release of JSON.parse(readFileSync(file, 'utf8')).releases) {
      const versions = packages.get(release.name) || []
      packages.set(release.name, [...versions, release])
    }
    return [...packages.values()].map((versions) => {
      const latest = versions.findLast((item) => !item.version.includes('-')) || versions.at(-1)
      const repository = 'https://github.com/' + latest.source.replace(/^github:/, '')
      return {
        name: latest.name,
        version: latest.version,
        description: latest.description,
        native: latest.native === true,
        slug: latest.source.replace(/^github:/, ''),
        tree: `${repository}/tree/${latest.commit}`,
        commit: latest.commit.slice(0, 7),
        older: versions.filter((item) => item !== latest).map((item) => item.version).reverse()
      }
    })
  }
}
