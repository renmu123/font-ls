#include <dwrite_3.h>
#include <wrl/client.h>
#include <cstdlib>
#include <memory>
#include <string>
#include <unordered_set>

#include "FontManagerImpl.h"

using Microsoft::WRL::ComPtr;

#define RETURN_ERROR_CODE(expr) \
  do { HRESULT error = (expr); if (FAILED(error)) return error; } while (false)

static std::wstring utf8ToUtf16(const char *input) {
  int length = MultiByteToWideChar(CP_UTF8, 0, input, -1, nullptr, 0);
  if (!length) return {};
  std::wstring result(length, L'\0');
  MultiByteToWideChar(CP_UTF8, 0, input, -1, &result[0], length);
  result.pop_back();
  return result;
}

static std::string utf16ToUtf8(const WCHAR *input) {
  int length = WideCharToMultiByte(CP_UTF8, 0, input, -1, nullptr, 0, nullptr, nullptr);
  if (!length) return {};
  std::string result(length, '\0');
  WideCharToMultiByte(CP_UTF8, 0, input, -1, &result[0], length, nullptr, nullptr);
  result.pop_back();
  return result;
}

static std::string localizedString(IDWriteLocalizedStrings *strings, const WCHAR *locale) {
  if (!strings) return {};
  BOOL exists = FALSE;
  UINT32 index = 0, length = 0;
  if (!locale || FAILED(strings->FindLocaleName(locale, &index, &exists)) || !exists) {
    if (FAILED(strings->FindLocaleName(L"en-us", &index, &exists)) || !exists) index = 0;
  }
  if (FAILED(strings->GetStringLength(index, &length))) return {};
  std::wstring str(length + 1, L'\0');
  if (FAILED(strings->GetString(index, &str[0], length + 1))) return {};
  return utf16ToUtf8(str.c_str());
}

// Both IDWriteFont and IDWriteFontFace3 supply the same font metadata.
template<typename Font>
static HRESULT resultFromFace(FontDescriptor **res, IDWriteFontFace *face, Font *font) {
  *res = nullptr;
  UINT32 count = 0;
  RETURN_ERROR_CODE(face->GetFiles(&count, nullptr));
  if (count != 1) return S_OK;

  ComPtr<IDWriteFontFile> file;
  ComPtr<IDWriteFontFileLoader> loader;
  ComPtr<IDWriteLocalFontFileLoader> local;
  RETURN_ERROR_CODE(face->GetFiles(&count, &file));
  RETURN_ERROR_CODE(file->GetLoader(&loader));
  if (FAILED(loader.As(&local))) return S_OK;

  const void *key;
  UINT32 keySize = 0, length = 0;
  RETURN_ERROR_CODE(file->GetReferenceKey(&key, &keySize));
  RETURN_ERROR_CODE(local->GetFilePathLengthFromKey(key, keySize, &length));
  std::wstring path(length + 1, L'\0');
  RETURN_ERROR_CODE(local->GetFilePathFromKey(key, keySize, &path[0], length + 1));

  ComPtr<IDWriteLocalizedStrings> names, postscript, style;
  BOOL exists;
  RETURN_ERROR_CODE(font->GetInformationalStrings(DWRITE_INFORMATIONAL_STRING_WIN32_FAMILY_NAMES, &names, &exists));
  RETURN_ERROR_CODE(font->GetInformationalStrings(DWRITE_INFORMATIONAL_STRING_POSTSCRIPT_NAME, &postscript, &exists));
  RETURN_ERROR_CODE(font->GetInformationalStrings(DWRITE_INFORMATIONAL_STRING_WIN32_SUBFAMILY_NAMES, &style, &exists));

  WCHAR locale[LOCALE_NAME_MAX_LENGTH] = {};
  GetUserDefaultLocaleName(locale, LOCALE_NAME_MAX_LENGTH);
  std::string family = localizedString(names.Get(), locale);
  ComPtr<IDWriteFontFace1> face1;
  bool monospace = SUCCEEDED(face->QueryInterface(IID_PPV_ARGS(&face1))) && face1->IsMonospacedFont();
  *res = new FontDescriptor(
    utf16ToUtf8(path.c_str()).c_str(),
    localizedString(postscript.Get(), locale).c_str(),
    family.c_str(), family.c_str(), localizedString(names.Get(), L"en-us").c_str(),
    localizedString(style.Get(), locale).c_str(),
    (FontWeight)font->GetWeight(), (FontWidth)font->GetStretch(),
    font->GetStyle() == DWRITE_FONT_STYLE_ITALIC, monospace
  );
  (*res)->faceIndex = face->GetIndex();
  return S_OK;
}

static HRESULT resultFromFont(FontDescriptor **res, IDWriteFont *font) {
  ComPtr<IDWriteFontFace> face;
  RETURN_ERROR_CODE(font->CreateFontFace(&face));
  return resultFromFace(res, face.Get(), font);
}

FontManagerImpl::FontManagerImpl() : instance_data(nullptr) {}
FontManagerImpl::~FontManagerImpl() {}

// Win32 can split weights into separate families (e.g. Segoe UI Semibold).
// Use the Win32 match to preserve the requested width when searching WWS.
long FontManagerImpl::resolveFont(FontDescriptor **result, const char *name, int weight, bool italic) {
  *result = nullptr;
  ComPtr<IDWriteFactory3> factory;
  RETURN_ERROR_CODE(DWriteCreateFactory(DWRITE_FACTORY_TYPE_ISOLATED, __uuidof(IDWriteFactory3),
    reinterpret_cast<IUnknown**>(factory.GetAddressOf())));
  ComPtr<IDWriteFontSet> fonts;
  RETURN_ERROR_CODE(factory->GetSystemFontSet(&fonts));
  std::wstring query = utf8ToUtf16(name);
  ComPtr<IDWriteFontFace3> best;
  int distance = 2000;
  for (auto id : {DWRITE_FONT_PROPERTY_ID_WIN32_FAMILY_NAME,
                  DWRITE_FONT_PROPERTY_ID_POSTSCRIPT_NAME,
                  DWRITE_FONT_PROPERTY_ID_WEIGHT_STRETCH_STYLE_FAMILY_NAME}) {
    // A family can share its name with the regular face's PostScript name.
    if (best && id == DWRITE_FONT_PROPERTY_ID_POSTSCRIPT_NAME) continue;
    const auto stretch = best ? best->GetStretch() : DWRITE_FONT_STRETCH_UNDEFINED;
    DWRITE_FONT_PROPERTY property = {id, query.c_str(), nullptr};
    ComPtr<IDWriteFontSet> matches;
    RETURN_ERROR_CODE(fonts->GetMatchingFonts(&property, 1, &matches));
    for (UINT32 i = 0; i < matches->GetFontCount(); ++i) {
      ComPtr<IDWriteFontFaceReference> ref;
      ComPtr<IDWriteFontFace3> face;
      if (FAILED(matches->GetFontFaceReference(i, &ref)) ||
          ref->GetSimulations() != DWRITE_FONT_SIMULATIONS_NONE ||
          ref->GetLocality() != DWRITE_LOCALITY_LOCAL ||
          FAILED(ref->CreateFontFace(&face))) continue;
      if (stretch != DWRITE_FONT_STRETCH_UNDEFINED && face->GetStretch() != stretch) continue;
      bool isItalic = face->GetStyle() == DWRITE_FONT_STYLE_ITALIC;
      int diff = std::abs((int)face->GetWeight() - weight) + (italic != isItalic ? 1000 : 0);
      if (diff < distance) {
        best = face;
        distance = diff;
        if (!distance) break;
      }
    }
    if (best && (!distance || id == DWRITE_FONT_PROPERTY_ID_POSTSCRIPT_NAME)) break;
  }
  return best ? resultFromFace(result, best.Get(), best.Get()) : S_OK;
}

long FontManagerImpl::getAvailableFonts(ResultSet **resultSet) {
  ComPtr<IDWriteFactory> factory;
  RETURN_ERROR_CODE(DWriteCreateFactory(DWRITE_FACTORY_TYPE_ISOLATED, __uuidof(IDWriteFactory),
    reinterpret_cast<IUnknown**>(factory.GetAddressOf())));
  ComPtr<IDWriteFontCollection> collection;
  RETURN_ERROR_CODE(factory->GetSystemFontCollection(&collection));

  std::unordered_set<std::string> psNames;
  *resultSet = new ResultSet();
  for (UINT32 i = 0; i < collection->GetFontFamilyCount(); ++i) {
    ComPtr<IDWriteFontFamily> family;
    if (FAILED(collection->GetFontFamily(i, &family))) continue;
    for (UINT32 j = 0; j < family->GetFontCount(); ++j) {
      ComPtr<IDWriteFont> font;
      FontDescriptor *result = nullptr;
      if (FAILED(family->GetFont(j, &font)) ||
          FAILED(resultFromFont(&result, font.Get())) || !result) continue;
      if (psNames.insert(result->postscriptName).second) {
        (*resultSet)->push_back(result);
      } else {
        delete result;
      }
    }
  }
  return S_OK;
}

bool resultMatches(FontDescriptor *result, FontDescriptor *desc) {
  if (desc->postscriptName && strcmp(desc->postscriptName, result->postscriptName) != 0)
    return false;

  if (desc->family && strcmp(desc->family, result->family) != 0)
    return false;

  if (desc->style && strcmp(desc->style, result->style) != 0)
    return false;

  if (desc->weight && desc->weight != result->weight)
    return false;

  if (desc->width && desc->width != result->width)
    return false;

  if (desc->italic != result->italic)
    return false;

  if (desc->monospace != result->monospace)
    return false;

  return true;
}

long FontManagerImpl::findFonts(ResultSet** fonts, FontDescriptor *desc) {
  RETURN_ERROR_CODE(getAvailableFonts(fonts));

  for (ResultSet::iterator it = (*fonts)->begin(); it != (*fonts)->end();) {
    if (!resultMatches(*it, desc)) {
      delete *it;
      it = (*fonts)->erase(it);
    } else {
      it++;
    }
  }

  return 0;
}

long FontManagerImpl::findFont(FontDescriptor **foundFont, FontDescriptor *desc) {
  *foundFont = nullptr;
  ResultSet *fonts = nullptr;
  RETURN_ERROR_CODE(getAvailableFonts(&fonts));
  std::unique_ptr<ResultSet> owner(fonts);
  if (fonts->empty()) return E_FAIL;

  // Preserve the legacy findFont fallback order using a single collection.
  FontDescriptor traits(nullptr, nullptr, nullptr, nullptr, nullptr, nullptr,
                        desc->weight, desc->width, desc->italic, false);
  FontDescriptor *fallback = nullptr;
  for (auto *font : *fonts) {
    if (resultMatches(font, desc)) {
      *foundFont = new FontDescriptor(font);
      return S_OK;
    }
    if (!fallback && resultMatches(font, &traits)) fallback = font;
  }
  *foundFont = new FontDescriptor(fallback ? fallback : fonts->front());
  return S_OK;
}

// custom text renderer used to determine the fallback font for a given char
class FontFallbackRenderer : public IDWriteTextRenderer {
public:
  ComPtr<IDWriteFontCollection> systemFonts;
  ComPtr<IDWriteFont> font;
  unsigned long refCount = 0;

  explicit FontFallbackRenderer(IDWriteFontCollection *collection) : systemFonts(collection) {}

  // IDWriteTextRenderer methods
  IFACEMETHOD(DrawGlyphRun)(
      void *clientDrawingContext,
      FLOAT baselineOriginX,
      FLOAT baselineOriginY,
      DWRITE_MEASURING_MODE measuringMode,
      DWRITE_GLYPH_RUN const *glyphRun,
      DWRITE_GLYPH_RUN_DESCRIPTION const *glyphRunDescription,
      IUnknown *clientDrawingEffect) {

    // save the font that was actually rendered
    return systemFonts->GetFontFromFontFace(glyphRun->fontFace, &font);
  }

  IFACEMETHOD(DrawUnderline)(
      void *clientDrawingContext,
      FLOAT baselineOriginX,
      FLOAT baselineOriginY,
      DWRITE_UNDERLINE const *underline,
      IUnknown *clientDrawingEffect) {
    return E_NOTIMPL;
  }


  IFACEMETHOD(DrawStrikethrough)(
      void *clientDrawingContext,
      FLOAT baselineOriginX,
      FLOAT baselineOriginY,
      DWRITE_STRIKETHROUGH const *strikethrough,
      IUnknown *clientDrawingEffect) {
    return E_NOTIMPL;
  }


  IFACEMETHOD(DrawInlineObject)(
      void *clientDrawingContext,
      FLOAT originX,
      FLOAT originY,
      IDWriteInlineObject *inlineObject,
      BOOL isSideways,
      BOOL isRightToLeft,
      IUnknown *clientDrawingEffect) {
    return E_NOTIMPL;
  }

  // IDWritePixelSnapping methods
  IFACEMETHOD(IsPixelSnappingDisabled)(void *clientDrawingContext, BOOL *isDisabled) {
    *isDisabled = FALSE;
    return S_OK;
  }

  IFACEMETHOD(GetCurrentTransform)(void *clientDrawingContext, DWRITE_MATRIX *transform) {
    const DWRITE_MATRIX ident = {1.0, 0.0, 0.0, 1.0, 0.0, 0.0};
    *transform = ident;
    return S_OK;
  }

  IFACEMETHOD(GetPixelsPerDip)(void *clientDrawingContext, FLOAT *pixelsPerDip) {
    *pixelsPerDip = 1.0f;
    return S_OK;
  }

  // IUnknown methods
  IFACEMETHOD_(unsigned long, AddRef)() {
    return InterlockedIncrement(&refCount);
  }

  IFACEMETHOD_(unsigned long,  Release)() {
    unsigned long newCount = InterlockedDecrement(&refCount);
    if (newCount == 0) {
      delete this;
      return 0;
    }

    return newCount;
  }

  IFACEMETHOD(QueryInterface)(IID const& riid, void **ppvObject) {
    if (__uuidof(IDWriteTextRenderer) == riid) {
      *ppvObject = this;
    } else if (__uuidof(IDWritePixelSnapping) == riid) {
      *ppvObject = this;
    } else if (__uuidof(IUnknown) == riid) {
      *ppvObject = this;
    } else {
      *ppvObject = nullptr;
      return E_FAIL;
    }

    this->AddRef();
    return S_OK;
  }
};

long FontManagerImpl::substituteFont(FontDescriptor **res, char *postscriptName, char *string) {
  ComPtr<IDWriteFactory> factory;
  RETURN_ERROR_CODE(DWriteCreateFactory(DWRITE_FACTORY_TYPE_ISOLATED, __uuidof(IDWriteFactory),
    reinterpret_cast<IUnknown**>(factory.GetAddressOf())));
  ComPtr<IDWriteFontCollection> collection;
  RETURN_ERROR_CODE(factory->GetSystemFontCollection(&collection));

  FontDescriptor *match = nullptr;
  if (FAILED(resolveFont(&match, postscriptName, FontWeightNormal, false))) {
    // Keep substituteFont available on systems predating IDWriteFactory3.
    FontDescriptor query(nullptr, postscriptName, nullptr, nullptr, nullptr, nullptr,
                         FontWeightUndefined, FontWidthUndefined, false, false);
    RETURN_ERROR_CODE(findFont(&match, &query));
  }
  std::unique_ptr<FontDescriptor> font(match);
  std::wstring family = utf8ToUtf16(font ? font->family : "");
  ComPtr<IDWriteTextFormat> format;
  RETURN_ERROR_CODE(factory->CreateTextFormat(
    family.c_str(), collection.Get(),
    font ? (DWRITE_FONT_WEIGHT)font->weight : DWRITE_FONT_WEIGHT_REGULAR,
    font && font->italic ? DWRITE_FONT_STYLE_ITALIC : DWRITE_FONT_STYLE_NORMAL,
    font ? (DWRITE_FONT_STRETCH)font->width : DWRITE_FONT_STRETCH_NORMAL,
    12.0, L"en-us", &format));

  std::wstring text = utf8ToUtf16(string);
  ComPtr<IDWriteTextLayout> layout;
  RETURN_ERROR_CODE(factory->CreateTextLayout(
    text.c_str(), static_cast<UINT32>(text.size()), format.Get(), 100.0, 100.0, &layout));

  ComPtr<FontFallbackRenderer> renderer(new FontFallbackRenderer(collection.Get()));
  RETURN_ERROR_CODE(layout->Draw(nullptr, renderer.Get(), 100.0, 100.0));
  return renderer->font ? resultFromFont(res, renderer->font.Get()) : S_OK;
}
