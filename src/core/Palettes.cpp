#include "Palettes.h"
#include <QDir>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QStandardPaths>
#include <algorithm>
#include <cmath>

namespace Palettes {

namespace {

QList<QColor> hex(std::initializer_list<const char*> l) {
    QList<QColor> c;
    for (const char* h : l) c << QColor(h);
    return c;
}

// hues spaced by the golden angle (maximally separated), bright
QList<QColor> golden(int n) {
    QList<QColor> c;
    for (int i = 0; i < n; ++i) c << QColor::fromHsvF(float(std::fmod(i * 137.508, 360.0) / 360.0), 0.75f, 1.0f);
    return c;
}

// Jmol / CPK element colours (by atomic number)
QMap<int, QColor> jmol() {
    static const char* t[] = {"",        "#FFFFFF", "#D9FFFF", "#CC80FF", "#C2FF00", "#FFB5B5", "#909090", "#3050F8", "#FF0D0D", "#90E050", "#B3E3F5",
                              "#AB5CF2", "#8AFF00", "#BFA6A6", "#F0C8A0", "#FF8000", "#FFFF30", "#1FF01F", "#80D1E3", "#8F40D4", "#3DFF00",
                              "#E6E6E6", "#BFC2C7", "#A6A6AB", "#8A99C7", "#9C7AC7", "#E06633", "#F090A0", "#50D050", "#C88033", "#7D80B0",
                              "#C28F8F", "#668F8F", "#BD80E3", "#FFA100", "#A62929", "#5CB8D1", "#702EB0", "#00FF00", "#94FFFF", "#94E0E0",
                              "#73C2C9", "#54B5B5", "#3B9E9E", "#248F8F", "#0A7D8C", "#006985", "#C0C0C0", "#FFD98F", "#A67573", "#668080",
                              "#9E63B5", "#D47A00", "#940094", "#429EB0", "#57178F", "#00C900", "#70D4FF", "#FFFFC7", "#D9FFC7", "#C7FFC7",
                              "#A3FFC7", "#8FFFC7", "#61FFC7", "#45FFC7", "#30FFC7", "#1FFFC7", "#00FF9C", "#00E675", "#00D452", "#00BF38",
                              "#00AB24", "#4DC2FF", "#4DA6FF", "#2194D6", "#267DAB", "#266696", "#175487", "#D0D0E0", "#FFD123", "#B8B8D0",
                              "#A6544D", "#575961", "#9E4FB5", "#AB5C00", "#754F45", "#428296", "#420066", "#007D00", "#70ABFA", "#00BAFF",
                              "#00A1FF", "#008FFF"};
    QMap<int, QColor> m;
    for (int z = 1; z < int(sizeof(t) / sizeof(t[0])); ++z) m[z] = QColor(t[z]);
    return m;
}

QList<Palette> builtin() {
    const QString sci = "Scientific & colour-blind safe", art = "Artists (inspired by)", ui = "Design systems & UI themes", theory = "Colour theory",
                  move = "Art movements & decades", nature = "Nature & science";
    Palette elem{nature, "Element colours (Jmol / CPK)", "Every element its standard chemistry colour: O red, N blue, Fe orange-brown, Cu copper, Au gold …",
                 hex({"#FF0D0D", "#3050F8", "#E06633", "#C88033", "#50D050"})};
    elem.byElement = jmol();
    return {
        {sci, "OpenTEM default", "The original element colours", hex({"#ff2828", "#28e63c", "#325aff", "#00e6e6", "#ff3cff", "#ffdc00", "#ff8c00", "#a078ff", "#78ffb4", "#ff78a0", "#b4dc3c", "#50b4ff"})},
        {sci, "Classic RGB", "Pure primaries and secondaries, as in most EDX software", hex({"#ff0000", "#00ff00", "#0066ff", "#00ffff", "#ff00ff", "#ffff00", "#ff8000", "#ffffff"})},
        {sci, "Okabe–Ito (colour-blind safe)", "Distinguishable with the common forms of colour blindness (Okabe & Ito 2008)", hex({"#E69F00", "#56B4E9", "#009E73", "#F0E442", "#0072B2", "#D55E00", "#CC79A7"})},
        {sci, "Tableau 10", "Balanced categorical palette", hex({"#4E79A7", "#F28E2B", "#E15759", "#76B7B2", "#59A14F", "#EDC948", "#B07AA1", "#FF9DA7", "#9C755F", "#BAB0AC"})},
        {sci, "ColorBrewer Set 1", "Strong categorical colours (Brewer)", hex({"#E41A1C", "#377EB8", "#4DAF4A", "#984EA3", "#FF7F00", "#FFFF33", "#A65628", "#F781BF"})},
        {sci, "Neon", "Maximum glow on black", hex({"#FF073A", "#39FF14", "#00F0FF", "#FFF01F", "#FF00FF", "#FF8C00", "#BC13FE", "#00FF9C"})},
        {sci, "Pastel", "Soft, low-saturation colours", hex({"#FFB3BA", "#BAFFC9", "#BAE1FF", "#FFFFBA", "#FFDFBA", "#E0BBE4", "#C7CEEA", "#B5EAD7"})},
        {art, "Andy Warhol — pop portraits", "Hot pink, turquoise, acid yellow: 1960s silkscreen pop", hex({"#FF3EA5", "#00C2C7", "#FFE600", "#FF7A00", "#7CFC00", "#8A5CFF", "#FF4F4F"})},
        {art, "Roy Lichtenstein — comic", "Primary comic-strip colours and Ben-Day dots", hex({"#E4002B", "#FFD400", "#1F6FE0", "#00A3E0", "#FFFFFF", "#FF8FA3"})},
        {art, "Piet Mondrian — composition", "De Stijl primaries", hex({"#DD0100", "#FAC901", "#2F6BD6", "#F0F0F0", "#7A7A7A"})},
        {art, "Vincent van Gogh — starry night", "Swirling blues against glowing yellows", hex({"#F2C94C", "#2F80ED", "#56CCF2", "#F2994A", "#A8E063", "#9B51E0"})},
        {art, "Vincent van Gogh — sunflowers", "Chrome yellows, ochres, olive and a touch of blue", hex({"#F6C324", "#E8891D", "#9AB83A", "#4F9EC4", "#C2582B", "#FFE9A3"})},
        {art, "Claude Monet — water lilies", "Impressionist greens, lilacs and pinks", hex({"#8FBF9F", "#6FA8DC", "#C39BD3", "#F7CAC9", "#A3D9A5", "#F6E3A1"})},
        {art, "Hokusai — great wave", "Prussian blue, foam, sand and a red seal", hex({"#3B6FA8", "#7FB2D9", "#F2E6C9", "#D9534F", "#E8C07D", "#9ED0E6"})},
        {art, "Gustav Klimt — golden phase", "Gold leaf, ochre, emerald and ruby", hex({"#D4AF37", "#E2A33E", "#7BAE3F", "#D94032", "#F5E6A8", "#4A90D9"})},
        {art, "Frida Kahlo — Mexican palette", "Vivid folk colours", hex({"#E63946", "#2A9D8F", "#F4A261", "#E9C46A", "#9B5DE5", "#06D6A0"})},
        {art, "Henri Matisse — cut-outs", "Gouache-painted paper: ultramarine, orange, lemon, green, magenta", hex({"#2E6BFF", "#FF4F00", "#FFD100", "#00A651", "#E4007C", "#00B5E2"})},
        {art, "Wassily Kandinsky — composition", "Bold abstract accents", hex({"#E63946", "#FFD60A", "#3A86FF", "#FB5607", "#8338EC", "#06D6A0"})},
        {art, "Mark Rothko — colour fields", "Warm, glowing fields of red, orange and saffron", hex({"#E03A3E", "#F15A24", "#F7931E", "#FBB03B", "#C2185B", "#FFD27F"})},
        {art, "Keith Haring — street pop", "Flat, loud, cheerful", hex({"#FF2E2E", "#FFD600", "#00B2FF", "#2ECC40", "#FF61C3", "#FF8C00"})},
        {art, "Yayoi Kusama — infinity dots", "Polka-dot red, pumpkin yellow, pink and white", hex({"#FF2D2D", "#FFE000", "#FF69B4", "#FFFFFF", "#FF8A00", "#B983FF"})},
        {art, "Jean-Michel Basquiat — crown", "Raw street colours", hex({"#F4C300", "#E03A3E", "#2B8CFF", "#2ECC40", "#FF851B", "#C455E0"})},
        {art, "J. M. W. Turner — sunset", "Luminous golds and hazy blues", hex({"#FDB813", "#F37021", "#E94E1B", "#FFD89B", "#8FB8DE", "#C9A0DC"})},
        {art, "Johannes Vermeer — pearl", "Ultramarine, lead-tin yellow, ochre", hex({"#3D6FC2", "#F2C14E", "#E6D3B3", "#C8553D", "#8FB3D9"})},
        {art, "Georgia O'Keeffe — desert flowers", "Petal pinks, sky blue, bone and terracotta", hex({"#F28AB2", "#6FB7E9", "#F1E3CB", "#D9663F", "#B57EDC", "#9FD39C"})},

        // ---- scientific / colour-blind safe (published values)
        {sci, "Paul Tol — bright", "Colour-blind safe qualitative scheme (P. Tol, SRON)", hex({"#4477AA", "#EE6677", "#228833", "#CCBB44", "#66CCEE", "#AA3377", "#BBBBBB"})},
        {sci, "Paul Tol — vibrant", "Colour-blind safe, vivid (P. Tol)", hex({"#EE7733", "#0077BB", "#33BBEE", "#EE3377", "#CC3311", "#009988", "#BBBBBB"})},
        {sci, "Paul Tol — muted", "Colour-blind safe, 9 colours (P. Tol)", hex({"#CC6677", "#332288", "#DDCC77", "#117733", "#88CCEE", "#882255", "#44AA99", "#999933", "#AA4499"})},
        {sci, "Paul Tol — light", "Light colours for dense maps (P. Tol)", hex({"#77AADD", "#EE8866", "#EEDD88", "#FFAABB", "#99DDFF", "#44BB99", "#BBCC33", "#AAAA00", "#DDDDDD"})},
        {sci, "Kelly — 22 maximum contrast", "Kenneth Kelly's colours of maximum contrast (1965), without white and black", hex({"#F3C300", "#875692", "#F38400", "#A1CAF1", "#BE0032", "#C2B280", "#848482", "#008856", "#E68FAC", "#0067A5", "#F99379", "#604E97", "#F6A600", "#B3446C", "#DCD300", "#882D17", "#8DB600", "#654522", "#E25822", "#2B3D26"})},
        {sci, "IBM colour-blind safe", "IBM Design Library accessible palette", hex({"#648FFF", "#785EF0", "#DC267F", "#FE6100", "#FFB000"})},
        {sci, "matplotlib / D3 category10", "The default categorical colours of matplotlib (tab10) and D3", hex({"#1F77B4", "#FF7F0E", "#2CA02C", "#D62728", "#9467BD", "#8C564B", "#E377C2", "#7F7F7F", "#BCBD22", "#17BECF"})},
        {sci, "Seaborn — deep", "seaborn default", hex({"#4C72B0", "#DD8452", "#55A868", "#C44E52", "#8172B3", "#937860", "#DA8BC3", "#8C8C8C", "#CCB974", "#64B5CD"})},
        {sci, "Seaborn — bright", "seaborn bright", hex({"#023EFF", "#FF7C00", "#1AC938", "#E8000B", "#8B2BE2", "#9F4800", "#F14CC1", "#A3A3A3", "#FFC400", "#00D7FF"})},
        {sci, "ColorBrewer Set 2", "Brewer: soft qualitative", hex({"#66C2A5", "#FC8D62", "#8DA0CB", "#E78AC3", "#A6D854", "#FFD92F", "#E5C494", "#B3B3B3"})},
        {sci, "ColorBrewer Set 3", "Brewer: 12 light qualitative colours", hex({"#8DD3C7", "#FFFFB3", "#BEBADA", "#FB8072", "#80B1D3", "#FDB462", "#B3DE69", "#FCCDE5", "#D9D9D9", "#BC80BD", "#CCEBC5", "#FFED6F"})},
        {sci, "ColorBrewer Dark 2", "Brewer: dark qualitative", hex({"#1B9E77", "#D95F02", "#7570B3", "#E7298A", "#66A61E", "#E6AB02", "#A6761D", "#666666"})},
        {sci, "ColorBrewer Paired", "Brewer: light/dark pairs", hex({"#A6CEE3", "#1F78B4", "#B2DF8A", "#33A02C", "#FB9A99", "#E31A1C", "#FDBF6F", "#FF7F00", "#CAB2D6", "#6A3D9A", "#FFFF99", "#B15928"})},
        {sci, "ColorBrewer Accent", "Brewer: accents", hex({"#7FC97F", "#BEAED4", "#FDC086", "#FFFF99", "#386CB0", "#F0027F", "#BF5B17", "#666666"})},
        // ---- design systems / UI themes
        {ui, "Material Design", "Google Material 500 tones", hex({"#F44336", "#E91E63", "#9C27B0", "#3F51B5", "#2196F3", "#00BCD4", "#4CAF50", "#CDDC39", "#FFC107", "#FF5722"})},
        {ui, "Apple system colours", "iOS / macOS system palette", hex({"#FF3B30", "#FF9500", "#FFCC00", "#34C759", "#5AC8FA", "#007AFF", "#5856D6", "#AF52DE", "#FF2D55"})},
        {ui, "Flat UI", "Flat design colours (2013)", hex({"#1ABC9C", "#2ECC71", "#3498DB", "#9B59B6", "#F1C40F", "#E67E22", "#E74C3C", "#95A5A6"})},
        {ui, "Nord", "Arctic, north-bluish theme (Nord aurora + frost)", hex({"#BF616A", "#D08770", "#EBCB8B", "#A3BE8C", "#B48EAD", "#88C0D0", "#81A1C1", "#5E81AC"})},
        {ui, "Solarized", "Ethan Schoonover's accent colours", hex({"#B58900", "#CB4B16", "#DC322F", "#D33682", "#6C71C4", "#268BD2", "#2AA198", "#859900"})},
        {ui, "Dracula", "Dark theme accents", hex({"#FF5555", "#FFB86C", "#F1FA8C", "#50FA7B", "#8BE9FD", "#BD93F9", "#FF79C6"})},
        {ui, "Gruvbox", "Retro groove (bright)", hex({"#FB4934", "#B8BB26", "#FABD2F", "#83A598", "#D3869B", "#8EC07C", "#FE8019"})},
        {ui, "Catppuccin Mocha", "Soothing pastel theme", hex({"#F38BA8", "#FAB387", "#F9E2AF", "#A6E3A1", "#94E2D5", "#89B4FA", "#CBA6F7", "#F5C2E7"})},
        // ---- colour theory
        {theory, "RYB colour wheel (Itten, 12 hues)", "The painter's 12-part colour wheel", hex({"#FE2712", "#FC600A", "#FB9902", "#FCCC1A", "#FEFE33", "#B2D732", "#66B032", "#347C98", "#0247FE", "#4424D6", "#8601AF", "#C21460"})},
        {theory, "Complementary pairs", "Red–green, blue–orange, yellow–violet (RYB opposites)", hex({"#FE2712", "#66B032", "#0247FE", "#FB9902", "#FEFE33", "#8601AF"})},
        {theory, "Triadic — primaries", "Red, yellow, blue and the secondaries between them", hex({"#FE2712", "#FEFE33", "#0247FE", "#FB9902", "#66B032", "#8601AF"})},
        {theory, "Analogous — warm", "Neighbouring warm hues", hex({"#C21460", "#FE2712", "#FC600A", "#FB9902", "#FCCC1A", "#FEFE33"})},
        {theory, "Analogous — cool", "Neighbouring cool hues", hex({"#B2D732", "#66B032", "#347C98", "#0247FE", "#4424D6", "#8601AF"})},
        {theory, "Golden-angle hues", "Hues spaced by 137.5° — every new colour as far from the others as possible", golden(12)},
        {theory, "Rainbow (ROYGBIV)", "Newton's seven spectral colours", hex({"#FF0000", "#FF7F00", "#FFFF00", "#00FF00", "#0000FF", "#4B0082", "#8B00FF"})},
        // ---- art movements & decades (own colour picks, inspired by)
        {move, "Art Nouveau (1890–1910)", "Gold, olive, amber, verdigris and cream", hex({"#C9A227", "#7A9A01", "#D17A22", "#6B9FA0", "#B5651D", "#E8D8A0"})},
        {move, "Art Deco (1920s)", "Gold, teal, silver, crimson, ivory, navy", hex({"#D4AF37", "#1B9AAA", "#C0C0C0", "#D7263D", "#F5E6C8", "#3D5A80"})},
        {move, "Bauhaus (1919–1933)", "Primary red, yellow, blue with grey", hex({"#E53935", "#FDD835", "#1E88E5", "#F5F5F5", "#9E9E9E"})},
        {move, "Russian Constructivism (1920s)", "Revolutionary red, ochre, off-white, grey", hex({"#D32F2F", "#FFC107", "#F5F5F5", "#8D8D8D", "#FF7043"})},
        {move, "Fauvism (1905)", "Wild, unmixed colour", hex({"#FF5E3A", "#2BC4AD", "#FFD23F", "#7B4BFF", "#3BCEAC", "#EE4266"})},
        {move, "Expressionism (1910s)", "Emotional, saturated contrasts", hex({"#E63946", "#F77F00", "#3A86FF", "#8338EC", "#2EC4B6", "#FFBE0B"})},
        {move, "Pop Art (1960s)", "Commercial, high-key colour", hex({"#FF1493", "#00BFFF", "#FFFF00", "#FF4500", "#32CD32", "#FF00FF"})},
        {move, "Psychedelic (late 1960s)", "Concert-poster day-glo", hex({"#FF6EC7", "#FFB300", "#7CFC00", "#00E5FF", "#B026FF", "#FF3D00"})},
        {move, "1970s retro", "Burnt orange, mustard, avocado, rust", hex({"#E07A1F", "#D9A404", "#8C9A3D", "#C4572B", "#6E8B74", "#F2C57C"})},
        {move, "Memphis (1980s)", "Memphis Group: candy pastels and squiggles", hex({"#FF6F91", "#FFC75F", "#00C9A7", "#845EC2", "#4D8076", "#F9F871"})},
        {move, "Synthwave (1980s)", "Neon grid, sunset magenta and cyan", hex({"#FF2A6D", "#05D9E8", "#D1F7FF", "#FF6C11", "#C100FF", "#F9C80E"})},
        {move, "1990s", "Bold 90s brights", hex({"#FF00CC", "#00FFFF", "#FFFF00", "#00FF66", "#9933FF", "#FF6600"})},
        {move, "Y2K (2000s)", "Frosted, metallic, translucent pastels", hex({"#B8E0F6", "#FF8AD8", "#C0C0C0", "#9EE493", "#A08CFF", "#6FE3FF"})},
        {move, "Vaporwave (2010s)", "Pastel neon nostalgia", hex({"#FF71CE", "#01CDFE", "#05FFA1", "#B967FF", "#FFFB96"})},
        {move, "Cyberpunk", "Acid yellow, cyan, hot red, toxic green", hex({"#FCEE0A", "#00F0FF", "#FF003C", "#39FF14", "#B300FF"})},
        // ---- nature & science
        {nature, "Aurora", "Northern lights", hex({"#00FF9C", "#7FFFD4", "#00BFFF", "#8A2BE2", "#FF69B4", "#B4FF4D"})},
        {nature, "Coral reef", "Corals, fish and lagoon water", hex({"#FF6F61", "#FFB347", "#40E0D0", "#1E90FF", "#FFD700", "#DA70D6"})},
        {nature, "Gemstones", "Ruby, sapphire, emerald, topaz, amethyst, aquamarine, citrine", hex({"#E0115F", "#2F6BD8", "#50C878", "#FFC87C", "#9966CC", "#7FFFD4", "#E4D00A"})},
        {nature, "Flame-test colours", "Li crimson, Na yellow, K lilac, Ca orange-red, Sr red, Ba apple green, Cu blue-green, B green", hex({"#DC143C", "#FFC500", "#C8A2C8", "#FF4500", "#FF2020", "#9ACD32", "#00CED1", "#39FF14"})},
        {nature, "Visible spectrum", "Violet 420 nm → red 680 nm", hex({"#8300B5", "#3D00FF", "#00A8FF", "#00FF5E", "#B6FF00", "#FFD000", "#FF5500", "#FF0000"})},
        elem,
        {"MetBrewer — Met Museum art", "Archambault", "MetBrewer (Blake R. Mills): inspired by works at the Metropolitan Museum of Art", hex({"#88a0dc", "#381a61", "#7c4b73", "#ed968c", "#ab3329", "#e78429", "#f9d14a"})},
        {"MetBrewer — Met Museum art", "Austria", "MetBrewer (Blake R. Mills): inspired by works at the Metropolitan Museum of Art", hex({"#a40000", "#16317d", "#007e2f", "#ffcd12", "#b86092", "#721b3e", "#00b7a7"})},
        {"MetBrewer — Met Museum art", "Benedictus", "MetBrewer (Blake R. Mills): inspired by works at the Metropolitan Museum of Art", hex({"#9a133d", "#b93961", "#d8527c", "#f28aaa", "#f9b4c9", "#f9e0e8", "#ffffff", "#eaf3ff", "#c5daf6", "#a1c2ed", "#6996e3", "#4060c8", "#1a318b"})},
        {"MetBrewer — Met Museum art", "Cassatt 1", "MetBrewer (Blake R. Mills): inspired by works at the Metropolitan Museum of Art", hex({"#b1615c", "#d88782", "#e3aba7", "#edd7d9", "#c9c9dd", "#9d9dc7", "#8282aa", "#5a5a83"})},
        {"MetBrewer — Met Museum art", "Cassatt 2", "MetBrewer (Blake R. Mills): inspired by works at the Metropolitan Museum of Art", hex({"#2d223c", "#574571", "#90719f", "#b695bc", "#dec5da", "#c1d1aa", "#7fa074", "#466c4b", "#2c4b27", "#0e2810"})},
        {"MetBrewer — Met Museum art", "Cross", "MetBrewer (Blake R. Mills): inspired by works at the Metropolitan Museum of Art", hex({"#c969a1", "#ce4441", "#ee8577", "#eb7926", "#ffbb44", "#859b6c", "#62929a", "#004f63", "#122451"})},
        {"MetBrewer — Met Museum art", "Degas", "MetBrewer (Blake R. Mills): inspired by works at the Metropolitan Museum of Art", hex({"#591d06", "#96410e", "#e5a335", "#556219", "#418979", "#2b614e", "#053c29"})},
        {"MetBrewer — Met Museum art", "Demuth", "MetBrewer (Blake R. Mills): inspired by works at the Metropolitan Museum of Art", hex({"#591c19", "#9b332b", "#b64f32", "#d39a2d", "#f7c267", "#b9b9b8", "#8b8b99", "#5d6174", "#41485f", "#262d42"})},
        {"MetBrewer — Met Museum art", "Derain", "MetBrewer (Blake R. Mills): inspired by works at the Metropolitan Museum of Art", hex({"#efc86e", "#97c684", "#6f9969", "#aab5d5", "#808fe1", "#5c66a8", "#454a74"})},
        {"MetBrewer — Met Museum art", "Egypt", "MetBrewer (Blake R. Mills): inspired by works at the Metropolitan Museum of Art", hex({"#dd5129", "#0f7ba2", "#43b284", "#fab255"})},
        {"MetBrewer — Met Museum art", "Gauguin", "MetBrewer (Blake R. Mills): inspired by works at the Metropolitan Museum of Art", hex({"#b04948", "#811e18", "#9e4013", "#c88a2c", "#4c6216", "#1a472a"})},
        {"MetBrewer — Met Museum art", "Greek", "MetBrewer (Blake R. Mills): inspired by works at the Metropolitan Museum of Art", hex({"#3c0d03", "#8d1c06", "#e67424", "#ed9b49", "#f5c34d"})},
        {"MetBrewer — Met Museum art", "Hiroshige", "MetBrewer (Blake R. Mills): inspired by works at the Metropolitan Museum of Art", hex({"#e76254", "#ef8a47", "#f7aa58", "#ffd06f", "#ffe6b7", "#aadce0", "#72bcd5", "#528fad", "#376795", "#1e466e"})},
        {"MetBrewer — Met Museum art", "Hokusai 1", "MetBrewer (Blake R. Mills): inspired by works at the Metropolitan Museum of Art", hex({"#6d2f20", "#b75347", "#df7e66", "#e09351", "#edc775", "#94b594", "#224b5e"})},
        {"MetBrewer — Met Museum art", "Hokusai 2", "MetBrewer (Blake R. Mills): inspired by works at the Metropolitan Museum of Art", hex({"#abc9c8", "#72aeb6", "#4692b0", "#2f70a1", "#134b73", "#0a3351"})},
        {"MetBrewer — Met Museum art", "Hokusai 3", "MetBrewer (Blake R. Mills): inspired by works at the Metropolitan Museum of Art", hex({"#d8d97a", "#95c36e", "#74c8c3", "#5a97c1", "#295384", "#0a2e57"})},
        {"MetBrewer — Met Museum art", "Homer 1", "MetBrewer (Blake R. Mills): inspired by works at the Metropolitan Museum of Art", hex({"#551f00", "#a62f00", "#df7700", "#f5b642", "#fff179", "#c3f4f6", "#6ad5e8", "#32b2da"})},
        {"MetBrewer — Met Museum art", "Homer 2", "MetBrewer (Blake R. Mills): inspired by works at the Metropolitan Museum of Art", hex({"#bf3626", "#e9851d", "#f9c53b", "#aeac4c", "#788f33", "#165d43"})},
        {"MetBrewer — Met Museum art", "Ingres", "MetBrewer (Blake R. Mills): inspired by works at the Metropolitan Museum of Art", hex({"#041d2c", "#06314e", "#18527e", "#2e77ab", "#d1b252", "#a97f2f", "#7e5522", "#472c0b"})},
        {"MetBrewer — Met Museum art", "Isfahan 1", "MetBrewer (Blake R. Mills): inspired by works at the Metropolitan Museum of Art", hex({"#4e3910", "#845d29", "#ae8548", "#e3c28b", "#4fb6ca", "#178f92", "#175f5d", "#054544"})},
        {"MetBrewer — Met Museum art", "Isfahan 2", "MetBrewer (Blake R. Mills): inspired by works at the Metropolitan Museum of Art", hex({"#d7aca1", "#ddc000", "#79ad41", "#34b6c6", "#4063a3"})},
        {"MetBrewer — Met Museum art", "Java", "MetBrewer (Blake R. Mills): inspired by works at the Metropolitan Museum of Art", hex({"#663171", "#cf3a36", "#ea7428", "#e2998a", "#0c7156"})},
        {"MetBrewer — Met Museum art", "Johnson", "MetBrewer (Blake R. Mills): inspired by works at the Metropolitan Museum of Art", hex({"#a00e00", "#d04e00", "#f6c200", "#0086a8", "#132b69"})},
        {"MetBrewer — Met Museum art", "Juarez", "MetBrewer (Blake R. Mills): inspired by works at the Metropolitan Museum of Art", hex({"#a82203", "#208cc0", "#f1af3a", "#cf5e4e", "#637b31", "#003967"})},
        {"MetBrewer — Met Museum art", "Kandinsky", "MetBrewer (Blake R. Mills): inspired by works at the Metropolitan Museum of Art", hex({"#3b7c70", "#ce9642", "#898e9f", "#3b3a3e"})},
        {"MetBrewer — Met Museum art", "Klimt", "MetBrewer (Blake R. Mills): inspired by works at the Metropolitan Museum of Art", hex({"#df9ed4", "#c93f55", "#eacc62", "#469d76", "#3c4b99", "#924099"})},
        {"MetBrewer — Met Museum art", "Lakota", "MetBrewer (Blake R. Mills): inspired by works at the Metropolitan Museum of Art", hex({"#04a3bd", "#f0be3d", "#931e18", "#da7901", "#247d3f", "#20235b"})},
        {"MetBrewer — Met Museum art", "Manet", "MetBrewer (Blake R. Mills): inspired by works at the Metropolitan Museum of Art", hex({"#3b2319", "#80521c", "#d29c44", "#ebc174", "#ede2cc", "#7ec5f4", "#4585b7", "#225e92", "#183571", "#43429b", "#5e65be"})},
        {"MetBrewer — Met Museum art", "Monet", "MetBrewer (Blake R. Mills): inspired by works at the Metropolitan Museum of Art", hex({"#4e6d58", "#749e89", "#abccbe", "#e3cacf", "#c399a2", "#9f6e71", "#41507b", "#7d87b2", "#c2cae3"})},
        {"MetBrewer — Met Museum art", "Moreau", "MetBrewer (Blake R. Mills): inspired by works at the Metropolitan Museum of Art", hex({"#421600", "#792504", "#bc7524", "#8dadca", "#527baa", "#104839", "#082844"})},
        {"MetBrewer — Met Museum art", "Morgenstern", "MetBrewer (Blake R. Mills): inspired by works at the Metropolitan Museum of Art", hex({"#98768e", "#b08ba5", "#c7a2b6", "#dfbbc8", "#ffc680", "#ffb178", "#db8872", "#a56457"})},
        {"MetBrewer — Met Museum art", "Nattier", "MetBrewer (Blake R. Mills): inspired by works at the Metropolitan Museum of Art", hex({"#52271c", "#944839", "#c08e39", "#7f793c", "#565c33", "#184948", "#022a2a"})},
        {"MetBrewer — Met Museum art", "Navajo", "MetBrewer (Blake R. Mills): inspired by works at the Metropolitan Museum of Art", hex({"#660d20", "#e59a52", "#edce79", "#094568", "#e1c59a"})},
        {"MetBrewer — Met Museum art", "New Kingdom", "MetBrewer (Blake R. Mills): inspired by works at the Metropolitan Museum of Art", hex({"#e1846c", "#9eb4e0", "#e6bb9e", "#9c6849", "#735852"})},
        {"MetBrewer — Met Museum art", "Nizami", "MetBrewer (Blake R. Mills): inspired by works at the Metropolitan Museum of Art", hex({"#dd7867", "#b83326", "#c8570d", "#edb144", "#8cc8bc", "#7da7ea", "#5773c0", "#1d4497"})},
        {"MetBrewer — Met Museum art", "OKeeffe 1", "MetBrewer (Blake R. Mills): inspired by works at the Metropolitan Museum of Art", hex({"#6b200c", "#973d21", "#da6c42", "#ee956a", "#fbc2a9", "#f6f2ee", "#bad6f9", "#7db0ea", "#447fdd", "#225bb2", "#133e7e"})},
        {"MetBrewer — Met Museum art", "OKeeffe 2", "MetBrewer (Blake R. Mills): inspired by works at the Metropolitan Museum of Art", hex({"#fbe3c2", "#f2c88f", "#ecb27d", "#e69c6b", "#d37750", "#b9563f", "#92351e"})},
        {"MetBrewer — Met Museum art", "Paquin", "MetBrewer (Blake R. Mills): inspired by works at the Metropolitan Museum of Art", hex({"#831818", "#c62320", "#f05b43", "#f78462", "#feac81", "#f7dea3", "#ced1af", "#98ab76", "#748f46", "#47632a", "#275024"})},
        {"MetBrewer — Met Museum art", "Peru 1", "MetBrewer (Blake R. Mills): inspired by works at the Metropolitan Museum of Art", hex({"#b5361c", "#e35e28", "#1c9d7c", "#31c7ba", "#369cc9", "#3a507f"})},
        {"MetBrewer — Met Museum art", "Peru 2", "MetBrewer (Blake R. Mills): inspired by works at the Metropolitan Museum of Art", hex({"#65150b", "#961f1f", "#c0431f", "#f19425", "#c59349", "#533d14"})},
        {"MetBrewer — Met Museum art", "Pillement", "MetBrewer (Blake R. Mills): inspired by works at the Metropolitan Museum of Art", hex({"#a9845b", "#697852", "#738e8e", "#44636f", "#2b4655", "#0f252f"})},
        {"MetBrewer — Met Museum art", "Pissaro", "MetBrewer (Blake R. Mills): inspired by works at the Metropolitan Museum of Art", hex({"#134130", "#4c825d", "#8cae9e", "#8dc7dc", "#508ca7", "#1a5270", "#0e2a4d"})},
        {"MetBrewer — Met Museum art", "Redon", "MetBrewer (Blake R. Mills): inspired by works at the Metropolitan Museum of Art", hex({"#5b859e", "#1e395f", "#75884b", "#1e5a46", "#df8d71", "#af4f2f", "#d48f90", "#732f30", "#ab84a5", "#59385c", "#d8b847", "#b38711"})},
        {"MetBrewer — Met Museum art", "Renoir", "MetBrewer (Blake R. Mills): inspired by works at the Metropolitan Museum of Art", hex({"#17154f", "#2f357c", "#6c5d9e", "#9d9cd5", "#b0799a", "#f6b3b0", "#e48171", "#bf3729", "#e69b00", "#f5bb50", "#ada43b", "#355828"})},
        {"MetBrewer — Met Museum art", "Signac", "MetBrewer (Blake R. Mills): inspired by works at the Metropolitan Museum of Art", hex({"#fbe183", "#f4c40f", "#fe9b00", "#d8443c", "#9b3441", "#de597c", "#e87b89", "#e6a2a6", "#aa7aa1", "#9f5691", "#633372", "#1f6e9c", "#2b9b81", "#92c051"})},
        {"MetBrewer — Met Museum art", "Tam", "MetBrewer (Blake R. Mills): inspired by works at the Metropolitan Museum of Art", hex({"#ffd353", "#ffb242", "#ef8737", "#de4f33", "#bb292c", "#9f2d55", "#62205f", "#341648"})},
        {"MetBrewer — Met Museum art", "Tara", "MetBrewer (Blake R. Mills): inspired by works at the Metropolitan Museum of Art", hex({"#eab1c6", "#d35e17", "#e18a1f", "#e9b109", "#829d44"})},
        {"MetBrewer — Met Museum art", "Thomas", "MetBrewer (Blake R. Mills): inspired by works at the Metropolitan Museum of Art", hex({"#b24422", "#c44d76", "#4457a5", "#13315f", "#b1a1cc", "#59386c", "#447861", "#7caf5c"})},
        {"MetBrewer — Met Museum art", "Tiepolo", "MetBrewer (Blake R. Mills): inspired by works at the Metropolitan Museum of Art", hex({"#802417", "#c06636", "#ce9344", "#e8b960", "#646e3b", "#2b5851", "#508ea2", "#17486f"})},
        {"MetBrewer — Met Museum art", "Troy", "MetBrewer (Blake R. Mills): inspired by works at the Metropolitan Museum of Art", hex({"#421401", "#6c1d0e", "#8b3a2b", "#c27668", "#7ba0b4", "#44728c", "#235070", "#0a2d46"})},
        {"MetBrewer — Met Museum art", "Tsimshian", "MetBrewer (Blake R. Mills): inspired by works at the Metropolitan Museum of Art", hex({"#582310", "#aa361d", "#82c45f", "#318f49", "#0cb4bb", "#2673a3", "#473d7d"})},
        {"MetBrewer — Met Museum art", "Van Gogh 1", "MetBrewer (Blake R. Mills): inspired by works at the Metropolitan Museum of Art", hex({"#2c2d54", "#434475", "#6b6ca3", "#969bc7", "#87bcbd", "#89ab7c", "#6f9954"})},
        {"MetBrewer — Met Museum art", "Van Gogh 2", "MetBrewer (Blake R. Mills): inspired by works at the Metropolitan Museum of Art", hex({"#bd3106", "#d9700e", "#e9a00e", "#eebe04", "#5b7314", "#c3d6ce", "#89a6bb", "#454b87"})},
        {"MetBrewer — Met Museum art", "Van Gogh 3", "MetBrewer (Blake R. Mills): inspired by works at the Metropolitan Museum of Art", hex({"#e7e5cc", "#c2d6a4", "#9cc184", "#669d62", "#3c7c3d", "#1f5b25", "#1e3d14", "#192813"})},
        {"MetBrewer — Met Museum art", "Veronese", "MetBrewer (Blake R. Mills): inspired by works at the Metropolitan Museum of Art", hex({"#67322e", "#99610a", "#c38f16", "#6e948c", "#2c6b67", "#175449", "#122c43"})},
        {"MetBrewer — Met Museum art", "Wissing", "MetBrewer (Blake R. Mills): inspired by works at the Metropolitan Museum of Art", hex({"#4b1d0d", "#7c291e", "#ba7233", "#3a4421", "#2d5380"})},
        {"Wes Anderson films", "Bottle Rocket 1", "wesanderson R package (K. Ram, MIT): colours from the films", hex({"#A42820", "#5F5647", "#9B110E", "#3F5151", "#4E2A1E", "#550307", "#0C1707"})},
        {"Wes Anderson films", "Bottle Rocket 2", "wesanderson R package (K. Ram, MIT): colours from the films", hex({"#FAD510", "#CB2314", "#273046", "#354823", "#1E1E1E"})},
        {"Wes Anderson films", "Rushmore 1", "wesanderson R package (K. Ram, MIT): colours from the films", hex({"#E1BD6D", "#EABE94", "#0B775E", "#35274A", "#F2300F"})},
        {"Wes Anderson films", "Royal 1", "wesanderson R package (K. Ram, MIT): colours from the films", hex({"#899DA4", "#C93312", "#FAEFD1", "#DC863B"})},
        {"Wes Anderson films", "Royal 2", "wesanderson R package (K. Ram, MIT): colours from the films", hex({"#9A8822", "#F5CDB4", "#F8AFA8", "#FDDDA0", "#74A089"})},
        {"Wes Anderson films", "Zissou 1", "wesanderson R package (K. Ram, MIT): colours from the films", hex({"#3B9AB2", "#78B7C5", "#EBCC2A", "#E1AF00", "#F21A00"})},
        {"Wes Anderson films", "Darjeeling 1", "wesanderson R package (K. Ram, MIT): colours from the films", hex({"#FF0000", "#00A08A", "#F2AD00", "#F98400", "#5BBCD6"})},
        {"Wes Anderson films", "Darjeeling 2", "wesanderson R package (K. Ram, MIT): colours from the films", hex({"#ECCBAE", "#046C9A", "#D69C4E", "#ABDDDE", "#000000"})},
        {"Wes Anderson films", "Chevalier 1", "wesanderson R package (K. Ram, MIT): colours from the films", hex({"#446455", "#FDD262", "#D3DDDC", "#C7B19C"})},
        {"Wes Anderson films", "Fantastic Fox 1", "wesanderson R package (K. Ram, MIT): colours from the films", hex({"#DD8D29", "#E2D200", "#46ACC8", "#E58601", "#B40F20"})},
        {"Wes Anderson films", "Moonrise 1", "wesanderson R package (K. Ram, MIT): colours from the films", hex({"#F3DF6C", "#CEAB07", "#D5D5D3", "#24281A"})},
        {"Wes Anderson films", "Moonrise 2", "wesanderson R package (K. Ram, MIT): colours from the films", hex({"#798E87", "#C27D38", "#CCC591", "#29211F"})},
        {"Wes Anderson films", "Moonrise 3", "wesanderson R package (K. Ram, MIT): colours from the films", hex({"#85D4E3", "#F4B5BD", "#9C964A", "#CDC08C", "#FAD77B"})},
        {"Wes Anderson films", "Cavalcanti 1", "wesanderson R package (K. Ram, MIT): colours from the films", hex({"#D8B70A", "#02401B", "#A2A475", "#81A88D", "#972D15"})},
        {"Wes Anderson films", "Grand Budapest 1", "wesanderson R package (K. Ram, MIT): colours from the films", hex({"#F1BB7B", "#FD6467", "#5B1A18", "#D67236"})},
        {"Wes Anderson films", "Grand Budapest 2", "wesanderson R package (K. Ram, MIT): colours from the films", hex({"#E6A0C4", "#C6CDF7", "#D8A499", "#7294D4"})},
        {"Wes Anderson films", "Isleof Dogs 1", "wesanderson R package (K. Ram, MIT): colours from the films", hex({"#9986A5", "#79402E", "#CCBA72", "#0F0D0E", "#D9D0D3", "#8D8680"})},
        {"Wes Anderson films", "Isleof Dogs 2", "wesanderson R package (K. Ram, MIT): colours from the films", hex({"#EAD3BF", "#AA9486", "#B6854D", "#39312F", "#1C1718"})},
        {"Wes Anderson films", "French Dispatch", "wesanderson R package (K. Ram, MIT): colours from the films", hex({"#90D4CC", "#BD3027", "#B0AFA2", "#7FC0C6", "#9D9C85"})},
        {"Wes Anderson films", "Asteroid City 1", "wesanderson R package (K. Ram, MIT): colours from the films", hex({"#0A9F9D", "#CEB175", "#E54E21", "#6C8645", "#C18748"})},
        {"Wes Anderson films", "Asteroid City 2", "wesanderson R package (K. Ram, MIT): colours from the films", hex({"#C52E19", "#AC9765", "#54D8B1", "#b67c3b", "#175149", "#AF4E24"})},
        {"Wes Anderson films", "Asteroid City 3", "wesanderson R package (K. Ram, MIT): colours from the films", hex({"#FBA72A", "#D3D4D8", "#CB7A5C", "#5785C1"})},
    };
}

QList<Palette> loadUser() {
    QList<Palette> out;
    const QDir d(userDir());
    for (const QFileInfo& fi : d.entryInfoList({"*.json"}, QDir::Files, QDir::Name)) {
        QFile f(fi.absoluteFilePath());
        if (!f.open(QIODevice::ReadOnly)) continue;
        const QJsonObject o = QJsonDocument::fromJson(f.readAll()).object();
        const QString coll = o["collection"].toString(fi.completeBaseName());
        for (const QJsonValue& v : o["palettes"].toArray()) {
            const QJsonObject p = v.toObject();
            Palette pal;
            pal.collection = coll;
            pal.name = p["name"].toString();
            pal.description = p["description"].toString();
            for (const QJsonValue& c : p["colors"].toArray()) {
                QColor q(c.toString());
                if (q.isValid()) pal.colors << q;
            }
            if (!pal.name.isEmpty() && pal.colors.size() >= 2) out << pal;
        }
    }
    return out;
}

QList<Palette>& cache() {
    static QList<Palette> c;
    static bool loaded = false;
    if (!loaded) {
        c = builtin() + loadUser();
        loaded = true;
    }
    return c;
}

// CIE L*a*b* (D65) for perceptual distances and lightness
void toLab(const QColor& c, double& L, double& A, double& B) {
    auto lin = [](double v) { return v <= 0.04045 ? v / 12.92 : std::pow((v + 0.055) / 1.055, 2.4); };
    const double r = lin(c.redF()), g = lin(c.greenF()), b = lin(c.blueF());
    double X = (0.4124 * r + 0.3576 * g + 0.1805 * b) / 0.95047, Y = 0.2126 * r + 0.7152 * g + 0.0722 * b, Z = (0.0193 * r + 0.1192 * g + 0.9505 * b) / 1.08883;
    auto f = [](double t) { return t > 0.008856 ? std::cbrt(t) : 7.787 * t + 16.0 / 116; };
    L = 116 * f(Y) - 16;
    A = 500 * (f(X) - f(Y));
    B = 200 * (f(Y) - f(Z));
}

}  // namespace

QString userDir() {
    const QString d = QStandardPaths::writableLocation(QStandardPaths::AppDataLocation) + "/palettes";
    QDir().mkpath(d);
    return d;
}

QList<Palette> all() { return cache(); }

void reload() {
    cache() = builtin() + loadUser();
}

const Palette* find(const QString& key) {
    for (const Palette& p : cache())
        if (p.key() == key) return &p;
    // collections were renamed: fall back to the palette name alone
    const QString name = key.section(" / ", -1);
    for (const Palette& p : cache())
        if (p.name == name) return &p;
    return nullptr;
}

QColor visibleOnBlack(QColor c) {
    Palette one;
    one.colors << c;
    return pickForMaps(one, 1).value(0, c);
}

QList<QColor> pickForMaps(const Palette& p, int n) {
    if (n <= 0 || p.colors.isEmpty()) return {};
    // make every colour usable on black: lift dark tones (keep the hue), keep chroma
    struct C {
        QColor c;
        double L, A, B, chroma;
    };
    std::vector<C> cs;
    for (QColor c : p.colors) {
        double L, A, B;
        toLab(c, L, A, B);
        // visibility on black ≈ lightness plus a bonus for vividness (a pure red glows, a brown does not)
        auto vis = [](double L_, double A_, double B_) { return L_ + 0.2 * std::hypot(A_, B_); };
        if (vis(L, A, B) < 62) {  // too dull to read on black: lighten in HSL (same hue) until it is
            float h, s, l;
            c.getHslF(&h, &s, &l);
            for (int k = 0; k < 16 && vis(L, A, B) < 66; ++k) {
                l = std::min(0.92f, l + 0.06f);
                if (s < 0.25f && h >= 0) s = std::min(1.0f, s + 0.05f);
                c = QColor::fromHslF(h < 0 ? 0 : h, s, l);
                toLab(c, L, A, B);
            }
        }
        cs.push_back({c, L, A, B, std::hypot(A, B)});
    }
    auto dE = [&](int i, int j) {
        const C &a = cs[size_t(i)], &b = cs[size_t(j)];
        return std::sqrt(std::pow(a.L - b.L, 2) + std::pow(a.A - b.A, 2) + std::pow(a.B - b.B, 2));
    };
    // curated palettes are ordered on purpose: if the first n colours are already clearly distinct
    // (and none had to be lightened much), use them as they are
    if (int(cs.size()) >= n) {
        bool ok = true;
        for (int i = 0; i < n && ok; ++i)
            for (int j = 0; j < i && ok; ++j) ok = dE(i, j) >= 22;
        if (ok) {
            QList<QColor> out;
            for (int i = 0; i < n; ++i) out << cs[size_t(i)].c;
            return out;
        }
    }
    // otherwise greedy max–min selection in Lab, starting from the most vivid colour (grey/white last)
    std::vector<int> chosen;
    std::vector<char> used(cs.size(), 0);
    int first = 0;
    for (int i = 1; i < int(cs.size()); ++i)
        if (cs[size_t(i)].chroma + 0.2 * cs[size_t(i)].L > cs[size_t(first)].chroma + 0.2 * cs[size_t(first)].L) first = i;
    chosen.push_back(first);
    used[size_t(first)] = 1;
    while (int(chosen.size()) < std::min<int>(n, int(cs.size()))) {
        int best = -1;
        double bd = -1;
        for (int i = 0; i < int(cs.size()); ++i) {
            if (used[size_t(i)]) continue;
            double dmin = 1e9;
            for (int j : chosen) {
                const C &a = cs[size_t(i)], &b = cs[size_t(j)];
                dmin = std::min(dmin, std::sqrt(std::pow(a.L - b.L, 2) + std::pow(a.A - b.A, 2) + std::pow(a.B - b.B, 2)));
            }
            // prefer vivid colours; greys / near-neutrals only when nothing else is left
            const double ch = cs[size_t(i)].chroma;
            const double score = (dmin + 0.35 * ch) * (ch < 15 ? 0.45 : 1.0);
            if (score > bd) { bd = score; best = i; }
        }
        if (best < 0) break;
        chosen.push_back(best);
        used[size_t(best)] = 1;
    }
    std::sort(chosen.begin(), chosen.end());  // keep the palette's own order (red, green, blue … stays recognisable)
    QList<QColor> out;
    for (int i : chosen) out << cs[size_t(i)].c;
    // more elements than colours: reuse with alternating lighter / darker variants
    for (int k = 0; out.size() < n; ++k) {
        QColor c = out[k % chosen.size()];
        out << ((k / int(chosen.size())) % 2 == 0 ? c.lighter(130) : c.darker(115));
    }
    return out;
}

}  // namespace Palettes
