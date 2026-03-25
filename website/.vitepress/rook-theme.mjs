export default {
  name: 'rook-day',
  type: 'light',
  colors: {
    'editor.background': '#f3f7f1',
    'editor.foreground': '#12261e'
  },
  tokenColors: [
    { scope: ['comment'], settings: { foreground: '#5a6b62' } },
    { scope: ['keyword', 'storage', 'keyword.control'], settings: { foreground: '#0b6b47' } },
    { scope: ['string', 'string.quoted'], settings: { foreground: '#a03c14' } },
    { scope: ['constant.numeric', 'constant.language'], settings: { foreground: '#8a4b00' } },
    { scope: ['entity.name.type', 'support.type', 'entity.name.class'], settings: { foreground: '#1c55a8' } },
    { scope: ['variable', 'variable.other', 'punctuation', 'meta'], settings: { foreground: '#12261e' } }
  ]
}
