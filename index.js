let fontManager;
try {
  fontManager = require('./build/Release/fontmanager');
} catch (releaseNotFoundError) {
  try {
    fontManager = require('./build/Debug/fontmanager');
  } catch (debugNotFoundError) {
    throw new Error('There is no built binary for font-manager');
  }
}

function resolveFontSync({ name, weight = 400, italic = false }) {
  if (typeof name !== 'string' || !name.trim() || name.includes('\0')) {
    throw new TypeError('Expected a non-empty font name');
  }
  if (!Number.isInteger(weight) || weight < 1 || weight > 999 || typeof italic !== 'boolean') {
    throw new TypeError('Expected an integer weight from 1 to 999 and a boolean italic flag');
  }
  return fontManager.resolveFontSync(name.trim(), weight, italic);
}

module.exports = {
  resolveFontSync,
  findFontSync: (fontDescriptor) => fontManager.findFontSync(fontDescriptor),
  findFont: (fontDescriptor) => fontManager.findFont(fontDescriptor),
  findFontsSync: (fontDescriptor) => fontManager.findFontsSync(fontDescriptor),
  findFonts: (fontDescriptor) => fontManager.findFonts(fontDescriptor),
  getAvailableFontsSync: () => fontManager.getAvailableFontsSync(),
  getAvailableFonts: () => fontManager.getAvailableFonts(),
  substituteFontSync: (postscriptName, text) => fontManager.substituteFontSync(postscriptName, text),
  substituteFont: (postscriptName, text) => fontManager.substituteFont(postscriptName, text)
};
