// Every manual of the site. The menu, the front page of the docs, the search and prepare.mjs read it.
const manual = (source, name, title, text, description = text + '.') => ({ source, name, title, text, description, href: `/documentation/${name}.html` })

export const groups = [
  { title: 'Learn the language', pages: [
    { title: 'Language tour', text: 'Short programs with their output', href: '/tour.html' },
    { title: 'Playground', text: 'Edit and run Rook in your browser', href: '/playground.html' },
    manual('docs/language.md', 'language', 'Language guide', 'Types, functions, control flow, classes and imports'),
    manual('docs/advanced.md', 'advanced', 'Advanced features', 'Matching, generics, traits, coroutines, async and compile-time work'),
    manual('docs/generators.md', 'generators', 'Macros and generated code', 'Let libraries write methods and types for you', 'Choose between macros, comptime, derive and generate, and write libraries that generate Rook code.')
  ] },
  { title: 'Use the libraries', pages: [
    manual('docs/collections.md', 'collections', 'Collections', 'Arrays, maps, queues, Option and Result'),
    manual('docs/application.md', 'application', 'Application libraries', 'JSON, files, processes, HTTP and WebSocket'),
    manual('docs/library.md', 'library', 'Library reference', 'Every function and type of the standard library')
  ] },
  { title: 'Build projects', pages: [
    manual('docs/toolchain.md', 'toolchain', 'Projects and tools', 'Packages, tests, debugging, native builds and editors'),
    { title: 'Targets', text: 'Where Rook programs run and how each target was tested', href: '/targets.html' },
    manual('SDK.md', 'sdk', 'SDK contents', 'What the SDK archive contains')
  ] },
  { title: 'Work with C and C++', pages: [
    manual('docs/plugins.md', 'plugins', 'Native plugins', 'Typed Rook bindings for native code'),
    manual('docs/embedding.md', 'embedding', 'Embedding', 'Host the compiler or CastleVM in your application')
  ] }
]
export const manuals = groups.flatMap(group => group.pages).filter(page => page.source)
