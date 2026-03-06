export default {
  name: 'rook-night',
  type: 'dark',
  colors: {
    'editor.background': '#1d2048',
    'editor.foreground': '#e9ebff'
  },
  tokenColors: [
    { scope: ['comment'], settings: { foreground: '#a3a8d8' } },
    { scope: ['keyword', 'storage', 'keyword.control'], settings: { foreground: '#ff9fa8' } },
    { scope: ['string', 'string.quoted'], settings: { foreground: '#a5e8b5' } },
    { scope: ['constant.numeric', 'constant.language'], settings: { foreground: '#ffdf8e' } },
    { scope: ['entity.name.type', 'support.type', 'entity.name.class'], settings: { foreground: '#8fdcf5' } },
    { scope: ['variable', 'variable.other', 'punctuation', 'meta'], settings: { foreground: '#e9ebff' } }
  ]
}
