// Display 128x64 della Mikro disegnato con juce::Graphics (font veri, icone vettoriali) e convertito a 1 bit.
// Due livelli: "ink" (testi e linee, soglia netta) e "tone" (aree sfumate, dithering ordinato Bayer 4x4,
// stabile da un frame all'altro: niente sfarfallio come col Floyd-Steinberg). Dove l'ink copre vince l'ink.
// Immagini preallocate: render() alloca solo il contesto grafico, e il ponte lo chiama solo a stato cambiato.
#pragma once

#include "Arp.h"

#include "Display.h"
#include "Moods.h"

#include <juce_graphics/juce_graphics.h>

namespace mikro
{
// Tutto quello che si vede sul display: solo interi, si confronta a ogni giro senza allocare
struct DisplayState
{
    int mode = 0;            // mikro::Mode
    int lastNote = -1, lastVelocity = 0, lastPad = -1;
    int mood = 0, transpose = 0;
    bool keyShown = false;           // NAV tenuto: si sceglie la tonalità
    int lowNote = 0, highNote = 0;   // note di pad 1 e pad 16
    uint16_t held = 0;               // pad che suonano adesso
    bool arp = false;                // arpeggiatore acceso nel modo attuale
    int knobFx = 0, knobValue = 0;   // effetto della manopola e valore
    bool knobShown = false;          // appena girata o cambiata: riquadro in primo piano
    int fixedVelocity = 0;           // forza uguale per tutte le note, 0 = segue il tocco
    bool velocityShown = false;      // appena accesa o spenta: riquadro in primo piano

    bool operator== (const DisplayState& o) const noexcept
    {
        return mode == o.mode && lastNote == o.lastNote && lastVelocity == o.lastVelocity && lastPad == o.lastPad
            && mood == o.mood && transpose == o.transpose && keyShown == o.keyShown && lowNote == o.lowNote && highNote == o.highNote && held == o.held
            && arp == o.arp && knobFx == o.knobFx && knobValue == o.knobValue && knobShown == o.knobShown
            && fixedVelocity == o.fixedVelocity && velocityShown == o.velocityShown;
    }
    bool operator!= (const DisplayState& o) const noexcept { return ! (*this == o); }
};

class DisplayRenderer
{
public:
    DisplayRenderer()
        : ink (juce::Image::ARGB, kDisplayW, kDisplayH, true, juce::SoftwareImageType()),
          tone (juce::Image::ARGB, kDisplayW, kDisplayH, true, juce::SoftwareImageType())
    {
    }

    static juce::String noteName (int note)
    {
        if (note < 0 || note > 127)
            return "--";
        return juce::String (scales::kRootNames[note % 12]) + juce::String (note / 12 - 2);   // 60 = C3
    }

    void render (const DisplayState& s, Display& out)
    {
        ink.clear (ink.getBounds());
        tone.clear (tone.getBounds(), juce::Colours::black);
        {
            juce::Graphics gi (ink), gt (tone);
            drawHeader (gi, s);
            if (s.mode == int (Mode::Chords))     drawChords (gi, gt, s);
            else if (s.mode == int (Mode::Drums)) drawDrums (gi, gt, s);
            else                                  drawKeys (gi, gt, s);
            if (s.keyShown)
                drawKey (gi, gt, s);
            else if (s.knobShown)
                drawKnob (gi, gt, s);
            else if (s.velocityShown)
                drawVelocity (gi, gt, s);
        }
        convert (out);
    }

    // Specchio a schermo: pixel accesi chiari su fondo scuro, con la griglia dell'LCD
    static void paintPreview (juce::Graphics& g, juce::Rectangle<float> area, const Display& d)
    {
        const juce::Colour glass (0xff0d1418), off (0xff16222a), on (0xffdcecff);
        g.setColour (glass);
        g.fillRoundedRectangle (area, 6.0f);
        const float cell = juce::jmin (area.getWidth() / kDisplayW, area.getHeight() / kDisplayH);
        const auto lcd = juce::Rectangle<float> (cell * kDisplayW, cell * kDisplayH).withCentre (area.getCentre());
        const float dot = cell > 2.5f ? cell - 0.6f : cell;
        const auto& fb = d.data();
        for (int y = 0; y < kDisplayH; ++y)
            for (int x = 0; x < kDisplayW; ++x)
            {
                const bool lit = (fb[size_t ((y >> 3) * kDisplayW + x)] >> (y & 7)) & 1;
                g.setColour (lit ? on : off);
                g.fillRect (lcd.getX() + float (x) * cell, lcd.getY() + float (y) * cell, dot, dot);
            }
    }

    static constexpr const char* kTitle = "BARCA MASCHINE";
    static constexpr double kSplashMs = 2600.0;

    // Animazione d'avvio: la barca attraversa lo schermo sulle onde, il titolo resta al centro
    void renderSplash (double ms, Display& out)
    {
        ink.clear (ink.getBounds());
        tone.clear (tone.getBounds(), juce::Colours::black);
        {
            juce::Graphics gi (ink), gt (tone);
            const float t = float (juce::jlimit (0.0, 1.0, ms / kSplashMs));

            // Cielo: sfumatura leggera dall'alto (dithering)
            gt.setGradientFill (juce::ColourGradient (juce::Colour::greyLevel (0.22f), 0.0f, 0.0f,
                                                      juce::Colours::black, 0.0f, 30.0f, false));
            gt.fillRect (0, 0, kDisplayW, 30);

            const auto ft = font (17.0f, true);
            const float tw = width (ft, kTitle);
            text (gi, kTitle, (kDisplayW - tw) * 0.5f, 22.0f, ft);

            // Onde: due sinusoidi che scorrono, mare sfumato sotto
            const float phase = float (ms) * 0.006f;
            auto waveY = [phase] (float x, float amp, float k, float off) { return off + amp * std::sin (x * k + phase); };
            juce::Path sea;
            sea.startNewSubPath (0.0f, waveY (0.0f, 1.6f, 0.18f, 50.0f));
            for (int x = 1; x <= kDisplayW; ++x)
                sea.lineTo (float (x), waveY (float (x), 1.6f, 0.18f, 50.0f));
            juce::Path fill (sea);
            fill.lineTo (float (kDisplayW), float (kDisplayH));
            fill.lineTo (0.0f, float (kDisplayH));
            fill.closeSubPath();
            gt.setGradientFill (juce::ColourGradient (juce::Colour::greyLevel (0.55f), 0.0f, 50.0f,
                                                      juce::Colour::greyLevel (0.12f), 0.0f, 64.0f, false));
            gt.fillPath (fill);
            gi.setColour (juce::Colours::white);
            gi.strokePath (sea, juce::PathStrokeType (1.0f));

            // Barca: da fuori a sinistra a fuori a destra, dondola sull'onda
            const float bx = -30.0f + t * (kDisplayW + 60.0f);
            const float by = waveY (bx, 1.6f, 0.18f, 50.0f);
            const float tilt = 0.12f * std::cos (bx * 0.18f + phase);
            juce::Path boat;
            boat.startNewSubPath (-14.0f, -4.0f);   // scafo
            boat.lineTo (14.0f, -4.0f);
            boat.lineTo (9.0f, 2.0f);
            boat.lineTo (-10.0f, 2.0f);
            boat.closeSubPath();
            boat.addRectangle (-0.5f, -24.0f, 1.5f, 20.0f);   // albero
            juce::Path sail;
            sail.addTriangle (1.5f, -23.0f, 1.5f, -6.0f, 12.0f, -6.0f);   // randa
            sail.addTriangle (-1.0f, -20.0f, -1.0f, -6.0f, -10.0f, -6.0f);   // fiocco
            const auto xf = juce::AffineTransform::rotation (tilt).translated (bx, by);
            gi.setColour (juce::Colours::black);   // la barca copre onde e titolo
            gi.strokePath (boat, juce::PathStrokeType (2.0f), xf);
            gi.strokePath (sail, juce::PathStrokeType (2.0f), xf);
            gi.fillPath (sail, xf);
            gi.setColour (juce::Colours::white);
            gi.fillPath (boat, xf);
            gi.fillPath (sail, xf);
            gi.setColour (juce::Colours::black);   // cucitura della vela
            gi.drawLine ({ juce::Point<float> (4.0f, -16.0f).transformedBy (xf), juce::Point<float> (7.0f, -9.0f).transformedBy (xf) }, 1.0f);
        }
        convert (out);
    }

private:
    juce::Image ink, tone;

    // DIN Condensed su macOS (tratto uniforme: regge bene la soglia a 1 bit); altrove la sans di sistema, stretta
    static juce::Font font (float size, bool heavy = false)
    {
        static const bool haveDin = juce::Font::findAllTypefaceNames().contains ("DIN Condensed");
        if (haveDin)
            return juce::Font (juce::FontOptions ("DIN Condensed", "Bold", size * 1.12f));
        return juce::Font (juce::FontOptions (size, heavy ? juce::Font::bold : juce::Font::plain)).withHorizontalScale (0.82f);
    }

    static float width (const juce::Font& f, const juce::String& t)
    {
        return juce::GlyphArrangement::getStringWidth (f, t);
    }

    // Testo con la riga di base in y (per allineare dimensioni diverse)
    static float text (juce::Graphics& g, const juce::String& t, float x, float baseline, const juce::Font& f,
                       juce::Colour c = juce::Colours::white)
    {
        g.setColour (c);
        g.setFont (f);
        g.drawSingleLineText (t, juce::roundToInt (x), juce::roundToInt (baseline));
        return x + width (f, t);
    }

    // Etichette piccole: font a pixel da 5 px (sotto i ~12 px un font vettoriale a 1 bit si sfalda)
    static int pixelText (juce::Graphics& g, const juce::String& t, int x, int top, juce::Colour c = juce::Colours::white)
    {
        g.setColour (c);
        for (auto p = t.getCharPointer(); ! p.isEmpty(); )
        {
            const auto ch = p.getAndAdvance();
            const Glyph& gl = kFont5[(ch >= 32 && ch < 128) ? ch - 32 : '?' - 32];
            for (int col = 0; col < gl.width; ++col)
                for (int row = 0; row < 5; ++row)
                    if ((gl.cols[col] >> row) & 1)
                        g.fillRect (x + col, top + row, 1, 1);
            x += gl.width + 1;
        }
        return x;
    }

    static int pixelWidth (const juce::String& t) { return Display::textWidth (t.toRawUTF8()); }

    // Il testo più grande possibile (fino a maxSize) che sta in maxW
    static juce::Font fitted (const juce::String& t, float maxSize, float maxW)
    {
        auto f = font (maxSize, true);
        for (float sz = maxSize; sz > 12.0f && width (f, t) > maxW; sz -= 1.0f)
            f = font (sz - 1.0f, true);
        return f;
    }


    void drawHeader (juce::Graphics& g, const DisplayState& s)
    {
        static const char* modes[] { "BATTERIA", "808", "MELODIA", "ACCORDI" };

        // Modo in negativo, a destra (con l'arpeggiatore acceso: "MELODIA+ARP")
        juce::String m (modes[juce::jlimit (0, kNumModes - 1, s.mode)]);
        if (s.arp)
            m << "+ARP";
        const int w = pixelWidth (m) + 6;
        g.setColour (juce::Colours::white);
        g.fillRoundedRectangle (float (kDisplayW - w), 1.0f, float (w), 9.0f, 1.5f);
        pixelText (g, m, kDisplayW - w + 3, 3, juce::Colours::black);

        // Titolo nello spazio che resta
        g.setColour (juce::Colours::white);
        auto titleFont = font (13.0f, true);
        for (float sz = 13.0f; sz > 8.0f && width (titleFont, kTitle) > float (kDisplayW - w - 3); sz -= 1.0f)
            titleFont = font (sz - 1.0f, true);
        text (g, kTitle, 0.0f, 10.0f, titleFont);

        // Riga del fondo, tratteggiata
        for (int x = 0; x < kDisplayW; x += 2)
            g.fillRect (x, 52, 1, 1);
    }

    // Riquadro vuoto sopra la schermata
    // copre tutta la fascia tra il titolo e la riga tratteggiata: sotto non deve spuntare niente
    static juce::Rectangle<int> popup (juce::Graphics& gi, juce::Graphics& gt)
    {
        const juce::Rectangle<int> area (0, 12, kDisplayW, 40), box (1, 13, kDisplayW - 2, 38);
        gi.setColour (juce::Colours::black);
        gi.fillRect (area);
        gt.setColour (juce::Colours::black);
        gt.fillRect (area);
        gi.setColour (juce::Colours::white);
        gi.drawRoundedRectangle (box.toFloat().reduced (0.5f), 2.0f, 1.0f);
        return box;
    }

    // NAV tenuto: la tonalità in grande, i pad 1-12 la cambiano
    void drawKey (juce::Graphics& gi, juce::Graphics& gt, const DisplayState& s)
    {
        const auto box = popup (gi, gt);
        const juce::String key (keyName (s.mood, s.transpose));
        text (gi, key, 4.0f, 33.0f, fitted (key, 20.0f, float (box.getWidth() - 8)));
        pixelText (gi, "PAD 1-12 = C ... B", box.getX() + 4, box.getBottom() - 9);
    }

    // Forza fissa appena accesa o spenta (CONTROL)
    void drawVelocity (juce::Graphics& gi, juce::Graphics& gt, const DisplayState& s)
    {
        const auto box = popup (gi, gt);
        const bool fixed = s.fixedVelocity > 0;
        text (gi, fixed ? "Forza fissa" : "Forza libera", 4.0f, 27.0f, font (13.0f, true));
        if (fixed)
            velocityBar (gi, gt, { box.getX() + 4, box.getY() + 21, box.getWidth() - 8, 11 }, s.fixedVelocity, true);
        else
            pixelText (gi, "SEGUE IL TOCCO", box.getX() + 4, box.getY() + 25);
        if (fixed)
            pixelText (gi, juce::String (s.fixedVelocity), box.getRight() - 4 - pixelWidth (juce::String (s.fixedVelocity)), 19);
    }

    // Manopola: riquadro sopra la schermata con il nome dell'effetto e il valore (barra sfumata)
    void drawKnob (juce::Graphics& gi, juce::Graphics& gt, const DisplayState& s)
    {
        const auto& k = mikro::kKnobFx[juce::jlimit (0, mikro::kNumKnobFx - 1, s.knobFx)];
        const auto box = popup (gi, gt);
        juce::String value;
        if (k.cc == mikro::kKnobFxDaw)
            value = "JOG / RIBBON";
        else if (k.cc == mikro::kKnobFxArpRate)
            value = mikro::kArpRateNames[juce::jlimit (0, mikro::kNumArpRates - 1, s.knobValue)];
        else if (k.cc == mikro::kKnobFxPitchBend || k.cc == 10)
            value = s.knobValue == 64 ? juce::String ("CENTRO") : (s.knobValue > 64 ? "+" : "") + juce::String (s.knobValue - 64);
        else
            value = juce::String (s.knobValue);

        // riga 1: effetto (grande) a sinistra, valore a destra
        const juce::String name (k.shortName);
        const float nameEnd = text (gi, name, 4.0f, 27.0f, fitted (name, 13.0f, 70.0f));
        const int vx = juce::jmax (juce::roundToInt (nameEnd) + 6, box.getRight() - 4 - pixelWidth (value));
        pixelText (gi, value, vx, 19);

        // riga 2: barra del valore, o il promemoria del tasto
        if (k.cc >= 0 || k.cc == mikro::kKnobFxPitchBend)
            velocityBar (gi, gt, { box.getX() + 4, box.getY() + 21, box.getWidth() - 8, 11 }, s.knobValue, true);
        else
            pixelText (gi, "GROUP = ALTRO EFFETTO", box.getX() + 4, box.getY() + 25);
    }

    void footer (juce::Graphics& g, const juce::String& t)
    {
        pixelText (g, t, 0, 57);
    }

    // Barra della velocity: contorno netto, riempimento sfumato (dithering) fino al valore
    void velocityBar (juce::Graphics& gi, juce::Graphics& gt, juce::Rectangle<int> r, int vel, bool solid = false)
    {
        gi.setColour (juce::Colours::white);
        gi.drawRect (r, 1);
        const auto inner = r.reduced (2);
        const int w = inner.getWidth() * juce::jlimit (0, 127, vel) / 127;
        if (w > 0)
        {
            gt.setGradientFill (juce::ColourGradient (juce::Colour::greyLevel (0.25f), float (inner.getX()), 0.0f,
                                                      juce::Colours::white, float (inner.getRight()), 0.0f, false));
            gt.fillRect (inner.withWidth (w));
            if (solid)   // nel riquadro della manopola il fondo nero copre le sfumature: barra piena
                gi.fillRect (inner.withWidth (w));
            gi.fillRect (inner.getX() + w - 1, inner.getY(), 1, inner.getHeight());   // bordo netto sul valore
        }
    }

    // Mappa 4x4 dei pad (pad 1 in basso a sinistra): suonati pieni, ultimo a mezzo tono
    void padMap (juce::Graphics& gi, juce::Graphics& gt, int x0, int y0, int cell, const DisplayState& s)
    {
        const int gap = 2;
        for (int p = 0; p < 16; ++p)
        {
            const int col = p % 4, row = 3 - p / 4;
            const juce::Rectangle<int> r (x0 + col * (cell + gap), y0 + row * (cell + gap), cell, cell);
            gi.setColour (juce::Colours::white);
            if ((s.held >> p) & 1)
                gi.fillRect (r);
            else
            {
                gi.drawRect (r, 1);
                if (p == s.lastPad)
                {
                    gt.setColour (juce::Colour::greyLevel (0.5f));
                    gt.fillRect (r.reduced (1));
                }
            }
        }
    }

    void drawDrums (juce::Graphics& gi, juce::Graphics& gt, const DisplayState& s)
    {
        // nota grande, poi "PAD" e il numero impilati nello spazio rimasto prima della mappa dei pad
        const auto big = fitted (noteName (s.lastNote), 28.0f, s.lastPad >= 0 ? 58.0f : 86.0f);
        const float end = text (gi, noteName (s.lastNote), 0.0f, 38.0f, big);
        if (s.lastPad >= 0)
        {
            const int lx = juce::roundToInt (end) + 5;
            pixelText (gi, "PAD", lx, 20);
            text (gi, juce::String (s.lastPad + 1), float (lx) - 1.0f, 38.0f, font (13.0f, true));
        }
        velocityBar (gi, gt, { 0, 42, 70, 7 }, s.lastVelocity);
        const juce::String v (s.lastNote >= 0 ? juce::String (s.lastVelocity) : juce::String ("--"));
        pixelText (gi, v, 88 - pixelWidth (v), 43);

        padMap (gi, gt, 93, 14, 7, s);
        footer (gi, juce::String ("PAD ") + noteName (s.lowNote) + " - " + noteName (s.highNote));
    }

    void drawKeys (juce::Graphics& gi, juce::Graphics& gt, const DisplayState& s)
    {
        const auto big = fitted (noteName (s.lastNote), 28.0f, 62.0f);
        text (gi, noteName (s.lastNote), 0.0f, 38.0f, big);

        pixelText (gi, juce::String (keyName (s.mood, s.transpose)), 0, 43);

        // Ottava di pianoforte: tasti della scala marcati, ultima nota piena
        const int x0 = 86, y0 = 15, kw = 6, kh = 32;
        static const int whitePc[] { 0, 2, 4, 5, 7, 9, 11 };
        static const int blackPc[] { 1, 3, -1, 6, 8, 10 };
        const int lastPc = s.lastNote >= 0 ? s.lastNote % 12 : -1;
        gi.setColour (juce::Colours::white);
        for (int k = 0; k < 7; ++k)
        {
            const juce::Rectangle<int> r (x0 + k * kw, y0, kw + 1, kh);
            const int pc = whitePc[k];
            if (pc == lastPc)
                gi.fillRect (r);
            else
            {
                gi.drawRect (r, 1);
                if (inMood (s.mood, s.transpose, pc))
                    gi.fillRect (r.getX() + 2, r.getBottom() - 5, kw - 3, 3);
            }
        }
        for (int k = 0; k < 6; ++k)
        {
            const int pc = blackPc[k];
            if (pc < 0)
                continue;
            const juce::Rectangle<int> r (x0 + k * kw + 4, y0, 5, kh * 6 / 10);
            gi.setColour (juce::Colours::black);   // copre i bordi dei tasti bianchi
            gi.fillRect (r);
            gi.setColour (juce::Colours::white);
            if (pc == lastPc || inMood (s.mood, s.transpose, pc))
            {
                gi.fillRect (r.reduced (pc == lastPc ? 0 : 1, 0));
                if (pc != lastPc)
                {
                    gi.setColour (juce::Colours::black);
                    gi.fillRect (r.reduced (2, 0).withTrimmedTop (2).withTrimmedBottom (2));
                }
            }
            else
            {
                gi.drawRect (r, 1);
                gt.setColour (juce::Colour::greyLevel (0.3f));
                gt.fillRect (r.reduced (1));
                gi.setColour (juce::Colours::transparentBlack);
            }
        }
        gi.setColour (juce::Colours::white);
        footer (gi, juce::String ("PAD ") + noteName (s.lowNote) + " - " + noteName (s.highNote));
        const juce::String name (mood (s.mood).shortName);   // l'atmosfera, a destra
        pixelText (gi, name, kDisplayW - pixelWidth (name), 57);
    }

    void drawChords (juce::Graphics& gi, juce::Graphics& gt, const DisplayState& s)
    {
        const bool any = s.lastPad >= 0;
        const juce::String name = any ? juce::String (padChordName (s.mood, s.transpose, s.lastPad)) : juce::String ("--");
        // altezza limitata: le gambe (j, g) non devono entrare nella riga sotto
        text (gi, name, 0.0f, 32.0f, fitted (name, 24.0f, 88.0f));
        // ogni fila di pad è un giro pronto da sinistra a destra: quale giro e a che passo si è
        if (any)
            pixelText (gi, "GIRO " + juce::String (s.lastPad / kLoopSteps + 1) + "  PASSO " + juce::String (s.lastPad % kLoopSteps + 1), 0, 43);
        else
            pixelText (gi, "UNA FILA = UN GIRO", 0, 43);
        padMap (gi, gt, 93, 14, 7, s);
        footer (gi, juce::String (moodLabel (s.mood, s.transpose)));
    }

    void convert (Display& out) const
    {
        static constexpr uint8_t bayer[4][4] { { 0, 8, 2, 10 }, { 12, 4, 14, 6 }, { 3, 11, 1, 9 }, { 15, 7, 13, 5 } };
        const juce::Image::BitmapData bi (ink, juce::Image::BitmapData::readOnly);
        const juce::Image::BitmapData bt (tone, juce::Image::BitmapData::readOnly);
        out.clear();
        for (int y = 0; y < kDisplayH; ++y)
            for (int x = 0; x < kDisplayW; ++x)
            {
                const auto* pi = reinterpret_cast<const juce::PixelARGB*> (bi.getPixelPointer (x, y));
                const int a = pi->getAlpha();
                bool lit;
                if (a >= 110)   // coperto dall'ink: soglia sul colore (premoltiplicato)
                    lit = pi->getRed() * 2 > a;
                else            // area sfumata: dithering ordinato
                {
                    const auto* pt = reinterpret_cast<const juce::PixelARGB*> (bt.getPixelPointer (x, y));
                    lit = pt->getRed() > bayer[y & 3][x & 3] * 16 + 8;
                }
                if (lit)
                    out.pixel (x, y, true);
            }
    }
};
} // namespace mikro
