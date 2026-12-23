export default {
  name: 'rook-graphite',
  type: 'light',
  colors: {
    'editor.background': '#ecece8',
    'editor.foreground': '#1b1c20'
  },
  tokenColors: [
    { scope: ['comment'], settings: { foreground: '#6a6b72' } },
    { scope: ['keyword', 'storage', 'keyword.control'], settings: { foreground: '#2f5d62' } },
    { scope: ['string', 'string.quoted'], settings: { foreground: '#3d5c45' } },
    { scope: ['constant.numeric', 'constant.language'], settings: { foreground: '#6a4e2a' } },
    { scope: ['entity.name.type', 'support.type', 'entity.name.class'], settings: { foreground: '#3d5560' } },
    { scope: ['variable', 'variable.other'], settings: { foreground: '#1b1c20' } },
    { scope: ['punctuation', 'meta'], settings: { foreground: '#3f4046' } }
  ]
}
