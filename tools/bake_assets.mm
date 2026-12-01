// macOS host asset baker for GTA VI PS5 native UI overlay.
// Compile: clang++ -O2 -std=c++17 bake_assets.mm -framework CoreGraphics -framework CoreText -framework Foundation -o bake_assets
// Run:     ./bake_assets ../src/UiAssets.h [preview_sheet.png]

#import <CoreGraphics/CoreGraphics.h>
#import <CoreText/CoreText.h>
#import <Foundation/Foundation.h>
#import <ImageIO/ImageIO.h>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

static CGContextRef MakeGrayCtx(int w, int h, std::vector<uint8_t>& buf) {
    buf.assign((size_t)w * h, 0);
    CGColorSpaceRef cs = CGColorSpaceCreateDeviceGray();
    CGContextRef ctx = CGBitmapContextCreate(buf.data(), w, h, 8, w, cs, kCGImageAlphaNone);
    CGColorSpaceRelease(cs);
    CGContextSetAllowsAntialiasing(ctx, true);
    CGContextSetShouldAntialias(ctx, true);
    CGContextSetAllowsFontSmoothing(ctx, false);
    CGContextSetShouldSmoothFonts(ctx, false);
    // Flip to top-down coordinates
    CGContextTranslateCTM(ctx, 0, h);
    CGContextScaleCTM(ctx, 1.0, -1.0);
    return ctx;
}

static std::vector<uint8_t> Pack4(const std::vector<uint8_t>& gray) {
    size_t n = gray.size();
    std::vector<uint8_t> out((n + 1) / 2, 0);
    for (size_t i = 0; i < n; i++) {
        uint8_t q = (uint8_t)((gray[i] * 15 + 127) / 255);
        if (i & 1) out[i >> 1] |= q;
        else out[i >> 1] |= (uint8_t)(q << 4);
    }
    return out;
}

struct BakedFont {
    std::string name;
    int height;
    uint8_t widths[95];
    uint8_t advances[95];
    uint32_t offsets[95];
    std::vector<uint8_t> packed;
};

static CTFontRef CreateFontByName(const char* psName, CGFloat size) {
    CFStringRef s = CFStringCreateWithCString(kCFAllocatorDefault, psName, kCFStringEncodingUTF8);
    CTFontRef f = CTFontCreateWithName(s, size, nullptr);
    CFRelease(s);
    return f;
}

static BakedFont BakeFont(const char* cName, const char* psName, CGFloat ptSize, int boxH, int baselineY, int extraTrack = 0) {
    BakedFont bf;
    bf.name = cName;
    bf.height = boxH;
    CTFontRef font = CreateFontByName(psName, ptSize);

    for (int idx = 0; idx < 95; idx++) {
        char ch = (char)(32 + idx);
        UniChar uc = (UniChar)ch;
        CGGlyph glyph = 0;
        CTFontGetGlyphsForCharacters(font, &uc, &glyph, 1);

        CGSize adv = CGSizeZero;
        CTFontGetAdvancesForGlyphs(font, kCTFontOrientationHorizontal, &glyph, &adv, 1);
        CGRect bbox = CTFontGetBoundingRectsForGlyphs(font, kCTFontOrientationHorizontal, &glyph, nullptr, 1);

        int advPx = (int)std::lround(adv.width) + extraTrack;
        if (advPx < 4) advPx = 4;
        if (advPx > 250) advPx = 250;

        int leftPad = 2;
        int minX = (int)std::floor(bbox.origin.x);
        int drawShiftX = (minX < 0) ? (-minX + 1) : 0;
        int rightEdge = (int)std::ceil(bbox.origin.x + bbox.size.width) + drawShiftX + 2;
        int gw = std::max(advPx + 2, rightEdge + leftPad);
        if (ch == ' ') gw = advPx;
        if (gw < 4) gw = 4;
        if (gw > 250) gw = 250;

        bf.widths[idx] = (uint8_t)gw;
        bf.advances[idx] = (uint8_t)advPx;
        bf.offsets[idx] = (uint32_t)bf.packed.size();

        std::vector<uint8_t> gray;
        CGColorSpaceRef cs = CGColorSpaceCreateDeviceGray();
        gray.assign((size_t)gw * boxH, 0);
        // Use standard bottom-up context for CoreText glyphs!
        CGContextRef ctx = CGBitmapContextCreate(gray.data(), gw, boxH, 8, gw, cs, kCGImageAlphaNone);
        CGColorSpaceRelease(cs);
        CGContextSetAllowsAntialiasing(ctx, true);
        CGContextSetShouldAntialias(ctx, true);
        CGContextSetShouldSmoothFonts(ctx, false);
        CGContextSetGrayFillColor(ctx, 1.0, 1.0);

        if (ch != ' ') {
            CGPoint pos = CGPointMake((CGFloat)(leftPad + drawShiftX), (CGFloat)(boxH - baselineY));
            CTFontDrawGlyphs(font, &glyph, &pos, 1, ctx);
        }
        CGContextRelease(ctx);

        auto pk = Pack4(gray);
        bf.packed.insert(bf.packed.end(), pk.begin(), pk.end());
    }
    CFRelease(font);
    return bf;
}

// ==================== VECTOR ICON RENDERERS ====================
static void SetupStroke(CGContextRef ctx, CGFloat lw) {
    CGContextSetGrayStrokeColor(ctx, 1.0, 1.0);
    CGContextSetGrayFillColor(ctx, 1.0, 1.0);
    CGContextSetLineWidth(ctx, lw);
    CGContextSetLineCap(ctx, kCGLineCapRound);
    CGContextSetLineJoin(ctx, kCGLineJoinRound);
}

static void DrawLogoVI(CGContextRef ctx, int w, int h) {
    // Scaled from exact 56x40 ref_pause_left.png hollow rose-pink outline geometry
    CGFloat sx = w / 56.0;
    CGFloat sy = h / 40.0;
    CGContextSetGrayStrokeColor(ctx, 1.0, 1.0);
    CGContextSetLineWidth(ctx, 1.85 * sx);
    CGContextSetLineJoin(ctx, kCGLineJoinMiter);
    CGContextSetMiterLimit(ctx, 10.0);

    // V polygon
    CGContextBeginPath(ctx);
    CGContextMoveToPoint(ctx, 2.5 * sx, 2.5 * sy);
    CGContextAddLineToPoint(ctx, 13.0 * sx, 2.5 * sy);
    CGContextAddLineToPoint(ctx, 19.5 * sx, 17.5 * sy);
    CGContextAddLineToPoint(ctx, 26.0 * sx, 2.5 * sy);
    CGContextAddLineToPoint(ctx, 36.5 * sx, 2.5 * sy);
    CGContextAddLineToPoint(ctx, 19.5 * sx, 37.5 * sy);
    CGContextClosePath(ctx);
    CGContextStrokePath(ctx);

    // I rectangle
    CGContextStrokeRect(ctx, CGRectMake(42.0 * sx, 2.5 * sy, 10.2 * sx, 35.0 * sy));
}

static void DrawStarPath(CGContextRef ctx, CGFloat cx, CGFloat cy, CGFloat rOut, CGFloat rIn) {
    CGContextBeginPath(ctx);
    for (int i = 0; i < 10; i++) {
        double ang = -M_PI / 2.0 + i * (M_PI / 5.0);
        CGFloat r = (i & 1) ? rIn : rOut;
        CGFloat x = cx + (CGFloat)(std::cos(ang) * r);
        CGFloat y = cy + (CGFloat)(std::sin(ang) * r);
        if (i == 0) CGContextMoveToPoint(ctx, x, y);
        else CGContextAddLineToPoint(ctx, x, y);
    }
    CGContextClosePath(ctx);
}

// Icon indices matching Menu::Icon enum:
// 0=NONE, 1=USER, 2=SHIELD, 3=HEART, 4=BOLT, 5=STAR, 6=CROSSHAIR, 7=CAR,
// 8=SLIDERS, 9=WRENCH, 10=FLIP, 11=GAUGE, 12=GLOBE, 13=CLOCK, 14=CLOUD,
// 15=PIN, 16=CHECK, 17=PLUS, 18=MINUS,
// 19=PARACHUTE, 20=JUMP, 21=SPRINT, 22=EYE_OFF, 23=STAR_OFF, 24=EXPLOSION,
// 25=BOMB, 26=FLAME, 27=METEOR, 28=VORTEX, 29=CLONE, 30=GRID, 31=LIST,
// 32=SWAP, 33=GEAR, 34=STOP, 35=POWER, 36=POWER_OFF, 37=SNOWFLAKE,
// 38=COMPASS, 39=ARROW_FWD, 40=ARROW_UP,
// 41=SUPERCAR, 42=MUSCLE, 43=SEDAN, 44=SUV, 45=OFFROAD, 46=BIKE,
// 47=AIRCRAFT, 48=BOAT, 49=SIREN, 50=TRUCK, 51=SUN, 52=FAST_FWD,
// 53=DASH, 54=NITRO, 55=BOOKMARK
static void DrawIcon(CGContextRef ctx, int iconId, bool solid, int sz) {
    CGFloat s = sz / 24.0;
    SetupStroke(ctx, 1.65 * s);

    switch (iconId) {
    case 1: { // USER
        if (solid) {
            CGContextFillEllipseInRect(ctx, CGRectMake(8.0 * s, 4.0 * s, 8.0 * s, 8.0 * s));
            CGContextBeginPath(ctx);
            CGContextMoveToPoint(ctx, 4.5 * s, 20.2 * s);
            CGContextAddQuadCurveToPoint(ctx, 4.5 * s, 14.2 * s, 12.0 * s, 14.2 * s);
            CGContextAddQuadCurveToPoint(ctx, 19.5 * s, 14.2 * s, 19.5 * s, 20.2 * s);
            CGContextClosePath(ctx);
            CGContextFillPath(ctx);
        } else {
            CGContextStrokeEllipseInRect(ctx, CGRectMake(8.2 * s, 4.2 * s, 7.6 * s, 7.6 * s));
            CGContextBeginPath(ctx);
            CGContextMoveToPoint(ctx, 4.8 * s, 19.8 * s);
            CGContextAddQuadCurveToPoint(ctx, 4.8 * s, 14.2 * s, 12.0 * s, 14.2 * s);
            CGContextAddQuadCurveToPoint(ctx, 19.2 * s, 14.2 * s, 19.2 * s, 19.8 * s);
            CGContextStrokePath(ctx);
        }
        break;
    }
    case 2: { // SHIELD
        CGContextBeginPath(ctx);
        CGContextMoveToPoint(ctx, 12.0 * s, 2.8 * s);
        CGContextAddLineToPoint(ctx, 4.6 * s, 5.9 * s);
        CGContextAddLineToPoint(ctx, 4.6 * s, 11.4 * s);
        CGContextAddCurveToPoint(ctx, 4.6 * s, 16.0 * s, 7.7 * s, 19.9 * s, 12.0 * s, 21.2 * s);
        CGContextAddCurveToPoint(ctx, 16.3 * s, 19.9 * s, 19.4 * s, 16.0 * s, 19.4 * s, 11.4 * s);
        CGContextAddLineToPoint(ctx, 19.4 * s, 5.9 * s);
        CGContextClosePath(ctx);
        if (solid) CGContextFillPath(ctx);
        else CGContextStrokePath(ctx);
        break;
    }
    case 3: { // HEART
        CGContextBeginPath(ctx);
        CGContextMoveToPoint(ctx, 12.0 * s, 20.2 * s);
        CGContextAddCurveToPoint(ctx, 6.2 * s, 16.2 * s, 3.0 * s, 13.0 * s, 3.0 * s, 8.8 * s);
        CGContextAddCurveToPoint(ctx, 3.0 * s, 5.5 * s, 5.5 * s, 3.8 * s, 8.0 * s, 3.8 * s);
        CGContextAddCurveToPoint(ctx, 9.9 * s, 3.8 * s, 11.2 * s, 4.9 * s, 12.0 * s, 6.4 * s);
        CGContextAddCurveToPoint(ctx, 12.8 * s, 4.9 * s, 14.1 * s, 3.8 * s, 16.0 * s, 3.8 * s);
        CGContextAddCurveToPoint(ctx, 18.5 * s, 3.8 * s, 21.0 * s, 5.5 * s, 21.0 * s, 8.8 * s);
        CGContextAddCurveToPoint(ctx, 21.0 * s, 13.0 * s, 17.8 * s, 16.2 * s, 12.0 * s, 20.2 * s);
        CGContextClosePath(ctx);
        if (solid) CGContextFillPath(ctx);
        else CGContextStrokePath(ctx);
        break;
    }
    case 4: { // BOLT
        CGContextBeginPath(ctx);
        CGContextMoveToPoint(ctx, 13.2 * s, 2.4 * s);
        CGContextAddLineToPoint(ctx, 4.5 * s, 13.4 * s);
        CGContextAddLineToPoint(ctx, 11.3 * s, 13.4 * s);
        CGContextAddLineToPoint(ctx, 10.4 * s, 21.6 * s);
        CGContextAddLineToPoint(ctx, 19.5 * s, 10.6 * s);
        CGContextAddLineToPoint(ctx, 12.7 * s, 10.6 * s);
        CGContextClosePath(ctx);
        if (solid) CGContextFillPath(ctx);
        else CGContextStrokePath(ctx);
        break;
    }
    case 5: { // STAR
        DrawStarPath(ctx, 12.0 * s, 12.4 * s, 9.6 * s, 4.3 * s);
        if (solid) CGContextFillPath(ctx);
        else CGContextStrokePath(ctx);
        break;
    }
    case 6: { // CROSSHAIR
        if (solid) CGContextSetLineWidth(ctx, 2.15 * s);
        CGContextStrokeEllipseInRect(ctx, CGRectMake(4.8 * s, 4.8 * s, 14.4 * s, 14.4 * s));
        CGContextBeginPath(ctx);
        CGContextMoveToPoint(ctx, 12 * s, 2.4 * s); CGContextAddLineToPoint(ctx, 12 * s, 6.2 * s);
        CGContextMoveToPoint(ctx, 12 * s, 17.8 * s); CGContextAddLineToPoint(ctx, 12 * s, 21.6 * s);
        CGContextMoveToPoint(ctx, 2.4 * s, 12 * s); CGContextAddLineToPoint(ctx, 6.2 * s, 12 * s);
        CGContextMoveToPoint(ctx, 17.8 * s, 12 * s); CGContextAddLineToPoint(ctx, 21.6 * s, 12 * s);
        CGContextStrokePath(ctx);
        if (solid) CGContextFillEllipseInRect(ctx, CGRectMake(9.8 * s, 9.8 * s, 4.4 * s, 4.4 * s));
        break;
    }
    case 7: { // CAR
        if (solid) {
            CGContextBeginPath(ctx);
            CGContextMoveToPoint(ctx, 5.2 * s, 11.2 * s);
            CGContextAddLineToPoint(ctx, 7.0 * s, 6.2 * s);
            CGContextAddLineToPoint(ctx, 17.0 * s, 6.2 * s);
            CGContextAddLineToPoint(ctx, 18.8 * s, 11.2 * s);
            CGContextAddLineToPoint(ctx, 21.2 * s, 12.2 * s);
            CGContextAddLineToPoint(ctx, 21.2 * s, 17.6 * s);
            CGContextAddLineToPoint(ctx, 2.8 * s, 17.6 * s);
            CGContextAddLineToPoint(ctx, 2.8 * s, 12.2 * s);
            CGContextClosePath(ctx);
            CGContextFillPath(ctx);
            CGContextFillRect(ctx, CGRectMake(4.0 * s, 17.0 * s, 3.0 * s, 2.6 * s));
            CGContextFillRect(ctx, CGRectMake(17.0 * s, 17.0 * s, 3.0 * s, 2.6 * s));
            // Cut out windshield + headlights
            CGContextSetGrayFillColor(ctx, 0.0, 1.0);
            CGContextBeginPath(ctx);
            CGContextMoveToPoint(ctx, 7.0 * s, 11.0 * s);
            CGContextAddLineToPoint(ctx, 8.2 * s, 7.8 * s);
            CGContextAddLineToPoint(ctx, 15.8 * s, 7.8 * s);
            CGContextAddLineToPoint(ctx, 17.0 * s, 11.0 * s);
            CGContextClosePath(ctx);
            CGContextFillPath(ctx);
            CGContextFillEllipseInRect(ctx, CGRectMake(5.3 * s, 13.3 * s, 2.6 * s, 2.6 * s));
            CGContextFillEllipseInRect(ctx, CGRectMake(16.1 * s, 13.3 * s, 2.6 * s, 2.6 * s));
        } else {
            CGContextBeginPath(ctx);
            CGContextMoveToPoint(ctx, 4.6 * s, 11.6 * s);
            CGContextAddLineToPoint(ctx, 6.6 * s, 6.4 * s);
            CGContextAddLineToPoint(ctx, 17.4 * s, 6.4 * s);
            CGContextAddLineToPoint(ctx, 19.4 * s, 11.6 * s);
            CGContextStrokePath(ctx);
            CGContextStrokeRect(ctx, CGRectMake(3.2 * s, 11.6 * s, 17.6 * s, 5.8 * s));
            CGContextBeginPath(ctx);
            CGContextMoveToPoint(ctx, 5.2 * s, 17.4 * s); CGContextAddLineToPoint(ctx, 5.2 * s, 19.5 * s);
            CGContextMoveToPoint(ctx, 18.8 * s, 17.4 * s); CGContextAddLineToPoint(ctx, 18.8 * s, 19.5 * s);
            CGContextStrokePath(ctx);
            CGContextFillEllipseInRect(ctx, CGRectMake(6.0 * s, 13.4 * s, 2.2 * s, 2.2 * s));
            CGContextFillEllipseInRect(ctx, CGRectMake(15.8 * s, 13.4 * s, 2.2 * s, 2.2 * s));
        }
        break;
    }
    case 8: { // SLIDERS (matches native GTA VI Settings sliders icon!)
        if (solid) CGContextSetLineWidth(ctx, 2.1 * s);
        CGFloat xs[3] = { 5.2f, 12.0f, 18.8f };
        CGFloat ys[3] = { 12.2f, 8.8f, 14.4f };
        for (int i = 0; i < 3; i++) {
            CGContextBeginPath(ctx);
            CGContextMoveToPoint(ctx, xs[i] * s, 4.0 * s);
            CGContextAddLineToPoint(ctx, xs[i] * s, (ys[i] - 2.3f) * s);
            CGContextMoveToPoint(ctx, xs[i] * s, (ys[i] + 2.3f) * s);
            CGContextAddLineToPoint(ctx, xs[i] * s, 20.0 * s);
            CGContextStrokePath(ctx);
            CGRect r = CGRectMake((xs[i] - 2.1f) * s, (ys[i] - 2.1f) * s, 4.2 * s, 4.2 * s);
            if (solid) CGContextFillEllipseInRect(ctx, r);
            else CGContextStrokeEllipseInRect(ctx, r);
        }
        break;
    }
    case 9: { // WRENCH
        if (solid) CGContextSetLineWidth(ctx, 2.2 * s);
        CGContextBeginPath(ctx);
        CGContextMoveToPoint(ctx, 5.2 * s, 18.8 * s);
        CGContextAddLineToPoint(ctx, 13.5 * s, 10.5 * s);
        CGContextStrokePath(ctx);
        CGContextBeginPath(ctx);
        CGContextAddArc(ctx, 16.5 * s, 7.5 * s, 4.2 * s, 0.35 * M_PI, 1.85 * M_PI, 0);
        CGContextStrokePath(ctx);
        if (solid) {
            CGContextFillEllipseInRect(ctx, CGRectMake(3.6 * s, 16.8 * s, 3.6 * s, 3.6 * s));
        }
        break;
    }
    case 10: { // FLIP (circular refresh arrow)
        if (solid) CGContextSetLineWidth(ctx, 2.15 * s);
        CGContextBeginPath(ctx);
        CGContextAddArc(ctx, 12.0 * s, 12.0 * s, 7.6 * s, -0.5 * M_PI, 1.0 * M_PI, 0);
        CGContextStrokePath(ctx);
        CGContextBeginPath(ctx);
        CGContextMoveToPoint(ctx, 4.4 * s, 6.2 * s);
        CGContextAddLineToPoint(ctx, 4.4 * s, 12.0 * s);
        CGContextAddLineToPoint(ctx, 10.2 * s, 12.0 * s);
        CGContextStrokePath(ctx);
        break;
    }
    case 11: { // GAUGE
        if (solid) CGContextSetLineWidth(ctx, 2.15 * s);
        CGContextBeginPath(ctx);
        CGContextAddArc(ctx, 12.0 * s, 14.5 * s, 8.2 * s, 0.92 * M_PI, 2.08 * M_PI, 0);
        CGContextStrokePath(ctx);
        CGContextBeginPath(ctx);
        CGContextMoveToPoint(ctx, 12.0 * s, 14.5 * s);
        CGContextAddLineToPoint(ctx, 16.4 * s, 9.8 * s);
        CGContextStrokePath(ctx);
        CGContextFillEllipseInRect(ctx, CGRectMake(10.2 * s, 12.7 * s, 3.6 * s, 3.6 * s));
        break;
    }
    case 12: { // GLOBE
        if (solid) CGContextSetLineWidth(ctx, 2.1 * s);
        CGContextStrokeEllipseInRect(ctx, CGRectMake(3.6 * s, 3.6 * s, 16.8 * s, 16.8 * s));
        CGContextStrokeEllipseInRect(ctx, CGRectMake(7.8 * s, 3.6 * s, 8.4 * s, 16.8 * s));
        CGContextBeginPath(ctx);
        CGContextMoveToPoint(ctx, 3.6 * s, 12.0 * s);
        CGContextAddLineToPoint(ctx, 20.4 * s, 12.0 * s);
        CGContextStrokePath(ctx);
        break;
    }
    case 13: { // CLOCK
        if (solid) {
            CGContextFillEllipseInRect(ctx, CGRectMake(3.2 * s, 3.2 * s, 17.6 * s, 17.6 * s));
            CGContextSetGrayStrokeColor(ctx, 0.0, 1.0);
            CGContextSetLineWidth(ctx, 2.0 * s);
            CGContextBeginPath(ctx);
            CGContextMoveToPoint(ctx, 12.0 * s, 7.2 * s);
            CGContextAddLineToPoint(ctx, 12.0 * s, 12.4 * s);
            CGContextAddLineToPoint(ctx, 15.6 * s, 14.6 * s);
            CGContextStrokePath(ctx);
        } else {
            CGContextStrokeEllipseInRect(ctx, CGRectMake(3.6 * s, 3.6 * s, 16.8 * s, 16.8 * s));
            CGContextBeginPath(ctx);
            CGContextMoveToPoint(ctx, 12.0 * s, 7.2 * s);
            CGContextAddLineToPoint(ctx, 12.0 * s, 12.2 * s);
            CGContextAddLineToPoint(ctx, 15.4 * s, 14.3 * s);
            CGContextStrokePath(ctx);
        }
        break;
    }
    case 14: { // CLOUD
        CGContextBeginPath(ctx);
        CGContextMoveToPoint(ctx, 7.0 * s, 18.2 * s);
        CGContextAddLineToPoint(ctx, 17.6 * s, 18.2 * s);
        CGContextAddCurveToPoint(ctx, 20.6 * s, 18.2 * s, 21.4 * s, 14.0 * s, 18.2 * s, 12.4 * s);
        CGContextAddCurveToPoint(ctx, 18.0 * s, 7.6 * s, 11.4 * s, 5.8 * s, 8.6 * s, 9.8 * s);
        CGContextAddCurveToPoint(ctx, 4.4 * s, 9.8 * s, 3.4 * s, 18.2 * s, 7.0 * s, 18.2 * s);
        CGContextClosePath(ctx);
        if (solid) CGContextFillPath(ctx);
        else CGContextStrokePath(ctx);
        break;
    }
    case 15: { // PIN
        CGContextBeginPath(ctx);
        CGContextMoveToPoint(ctx, 12.0 * s, 20.8 * s);
        CGContextAddCurveToPoint(ctx, 7.4 * s, 16.2 * s, 5.6 * s, 13.0 * s, 5.6 * s, 9.8 * s);
        CGContextAddArc(ctx, 12.0 * s, 9.8 * s, 6.4 * s, M_PI, 0, 0);
        CGContextAddCurveToPoint(ctx, 18.4 * s, 13.0 * s, 16.6 * s, 16.2 * s, 12.0 * s, 20.8 * s);
        CGContextClosePath(ctx);
        if (solid) {
            CGContextFillPath(ctx);
            CGContextSetGrayFillColor(ctx, 0.0, 1.0);
            CGContextFillEllipseInRect(ctx, CGRectMake(9.6 * s, 7.4 * s, 4.8 * s, 4.8 * s));
        } else {
            CGContextStrokePath(ctx);
            CGContextStrokeEllipseInRect(ctx, CGRectMake(9.8 * s, 7.6 * s, 4.4 * s, 4.4 * s));
        }
        break;
    }
    case 16: { // CHECK
        if (solid) CGContextSetLineWidth(ctx, 2.3 * s);
        CGContextBeginPath(ctx);
        CGContextMoveToPoint(ctx, 5.0 * s, 12.6 * s);
        CGContextAddLineToPoint(ctx, 9.8 * s, 17.4 * s);
        CGContextAddLineToPoint(ctx, 19.2 * s, 7.2 * s);
        CGContextStrokePath(ctx);
        break;
    }
    case 17: { // PLUS
        if (solid) CGContextSetLineWidth(ctx, 2.3 * s);
        CGContextBeginPath(ctx);
        CGContextMoveToPoint(ctx, 12.0 * s, 5.2 * s); CGContextAddLineToPoint(ctx, 12.0 * s, 18.8 * s);
        CGContextMoveToPoint(ctx, 5.2 * s, 12.0 * s); CGContextAddLineToPoint(ctx, 18.8 * s, 12.0 * s);
        CGContextStrokePath(ctx);
        break;
    }
    case 18: { // MINUS
        if (solid) CGContextSetLineWidth(ctx, 2.3 * s);
        CGContextBeginPath(ctx);
        CGContextMoveToPoint(ctx, 5.2 * s, 12.0 * s); CGContextAddLineToPoint(ctx, 18.8 * s, 12.0 * s);
        CGContextStrokePath(ctx);
        break;
    }
    case 19: { // PARACHUTE (No fall damage)
        CGContextBeginPath(ctx);
        CGContextAddArc(ctx, 12.0 * s, 11.4 * s, 8.2 * s, M_PI, 0.0, 0);
        CGContextClosePath(ctx);
        if (solid) CGContextFillPath(ctx);
        else CGContextStrokePath(ctx);
        if (solid) CGContextSetLineWidth(ctx, 1.85 * s);
        CGContextBeginPath(ctx);
        CGContextMoveToPoint(ctx, 5.2 * s, 11.4 * s);  CGContextAddLineToPoint(ctx, 12.0 * s, 19.6 * s);
        CGContextMoveToPoint(ctx, 12.0 * s, 11.4 * s); CGContextAddLineToPoint(ctx, 12.0 * s, 19.6 * s);
        CGContextMoveToPoint(ctx, 18.8 * s, 11.4 * s); CGContextAddLineToPoint(ctx, 12.0 * s, 19.6 * s);
        CGContextStrokePath(ctx);
        CGContextFillEllipseInRect(ctx, CGRectMake(10.5 * s, 18.8 * s, 3.0 * s, 3.0 * s));
        break;
    }
    case 20: { // JUMP (Super jump / Vehicle jump — spring leap off base)
        if (solid) CGContextSetLineWidth(ctx, 2.15 * s);
        // Ground spring pad
        CGContextBeginPath(ctx);
        CGContextMoveToPoint(ctx, 5.4 * s, 20.4 * s);
        CGContextAddLineToPoint(ctx, 18.6 * s, 20.4 * s);
        // Upward shaft + double leap chevrons
        CGContextMoveToPoint(ctx, 12.0 * s, 17.2 * s);
        CGContextAddLineToPoint(ctx, 12.0 * s, 4.4 * s);
        CGContextMoveToPoint(ctx, 6.8 * s, 9.4 * s);
        CGContextAddLineToPoint(ctx, 12.0 * s, 4.2 * s);
        CGContextAddLineToPoint(ctx, 17.2 * s, 9.4 * s);
        CGContextMoveToPoint(ctx, 8.2 * s, 14.2 * s);
        CGContextAddLineToPoint(ctx, 12.0 * s, 10.4 * s);
        CGContextAddLineToPoint(ctx, 15.8 * s, 14.2 * s);
        CGContextStrokePath(ctx);
        break;
    }
    case 21: { // SPRINT (Super sprint — dynamic runner + speed streaks)
        if (solid) CGContextSetLineWidth(ctx, 2.1 * s);
        CGRect headR = CGRectMake(14.0 * s, 3.0 * s, 3.8 * s, 3.8 * s);
        if (solid) CGContextFillEllipseInRect(ctx, headR);
        else CGContextStrokeEllipseInRect(ctx, headR);
        CGContextBeginPath(ctx);
        // Torso leaning forward
        CGContextMoveToPoint(ctx, 14.2 * s, 8.2 * s);
        CGContextAddLineToPoint(ctx, 11.2 * s, 13.6 * s);
        // Pumping arms
        CGContextMoveToPoint(ctx, 9.4 * s, 10.6 * s);
        CGContextAddLineToPoint(ctx, 13.4 * s, 8.6 * s);
        CGContextAddLineToPoint(ctx, 16.4 * s, 11.2 * s);
        CGContextAddLineToPoint(ctx, 19.6 * s, 9.8 * s);
        // Striding legs
        CGContextMoveToPoint(ctx, 11.2 * s, 13.6 * s);
        CGContextAddLineToPoint(ctx, 15.8 * s, 15.2 * s);
        CGContextAddLineToPoint(ctx, 14.4 * s, 20.6 * s);
        CGContextMoveToPoint(ctx, 11.2 * s, 13.6 * s);
        CGContextAddLineToPoint(ctx, 7.6 * s, 17.4 * s);
        CGContextAddLineToPoint(ctx, 4.2 * s, 18.2 * s);
        CGContextStrokePath(ctx);
        // Motion speed streaks
        CGContextSetLineWidth(ctx, (solid ? 1.65 : 1.35) * s);
        CGContextBeginPath(ctx);
        CGContextMoveToPoint(ctx, 3.4 * s, 8.4 * s);  CGContextAddLineToPoint(ctx, 7.4 * s, 8.4 * s);
        CGContextMoveToPoint(ctx, 2.6 * s, 12.2 * s); CGContextAddLineToPoint(ctx, 6.4 * s, 12.2 * s);
        CGContextStrokePath(ctx);
        break;
    }
    case 22: { // EYE_OFF (Never wanted — stealth / off-the-radar)
        if (solid) CGContextSetLineWidth(ctx, 2.0 * s);
        CGContextBeginPath(ctx);
        CGContextMoveToPoint(ctx, 2.8 * s, 12.0 * s);
        CGContextAddQuadCurveToPoint(ctx, 12.0 * s, 4.6 * s, 21.2 * s, 12.0 * s);
        CGContextAddQuadCurveToPoint(ctx, 12.0 * s, 19.4 * s, 2.8 * s, 12.0 * s);
        CGContextClosePath(ctx);
        if (solid) {
            CGContextFillPath(ctx);
            CGContextSetGrayFillColor(ctx, 0.0, 1.0);
            CGContextFillEllipseInRect(ctx, CGRectMake(8.8 * s, 8.8 * s, 6.4 * s, 6.4 * s));
            CGContextSetGrayFillColor(ctx, 1.0, 1.0);
            CGContextFillEllipseInRect(ctx, CGRectMake(10.3 * s, 10.3 * s, 3.4 * s, 3.4 * s));
        } else {
            CGContextStrokePath(ctx);
            CGContextStrokeEllipseInRect(ctx, CGRectMake(9.2 * s, 9.2 * s, 5.6 * s, 5.6 * s));
        }
        // Cutout gap + clean diagonal slash
        CGContextSetGrayStrokeColor(ctx, 0.0, 1.0);
        CGContextSetLineWidth(ctx, 3.8 * s);
        CGContextBeginPath(ctx);
        CGContextMoveToPoint(ctx, 4.0 * s, 4.0 * s); CGContextAddLineToPoint(ctx, 20.0 * s, 20.0 * s);
        CGContextStrokePath(ctx);
        CGContextSetGrayStrokeColor(ctx, 1.0, 1.0);
        CGContextSetLineWidth(ctx, (solid ? 2.1 : 1.7) * s);
        CGContextBeginPath(ctx);
        CGContextMoveToPoint(ctx, 4.2 * s, 4.2 * s); CGContextAddLineToPoint(ctx, 19.8 * s, 19.8 * s);
        CGContextStrokePath(ctx);
        break;
    }
    case 23: { // STAR_OFF (Clear wanted level)
        DrawStarPath(ctx, 12.0 * s, 12.2 * s, 8.9 * s, 4.0 * s);
        if (solid) CGContextFillPath(ctx);
        else CGContextStrokePath(ctx);
        CGContextSetGrayStrokeColor(ctx, 0.0, 1.0);
        CGContextSetLineWidth(ctx, 3.8 * s);
        CGContextBeginPath(ctx);
        CGContextMoveToPoint(ctx, 3.8 * s, 3.8 * s); CGContextAddLineToPoint(ctx, 20.2 * s, 20.2 * s);
        CGContextStrokePath(ctx);
        CGContextSetGrayStrokeColor(ctx, 1.0, 1.0);
        CGContextSetLineWidth(ctx, (solid ? 2.15 : 1.75) * s);
        CGContextBeginPath(ctx);
        CGContextMoveToPoint(ctx, 4.0 * s, 4.0 * s); CGContextAddLineToPoint(ctx, 20.0 * s, 20.0 * s);
        CGContextStrokePath(ctx);
        break;
    }
    case 24: { // EXPLOSION (Explode 10 m ahead — jagged radial blast)
        static const CGFloat kRadOut[8] = { 9.8f, 8.4f, 9.6f, 8.6f, 9.8f, 8.2f, 9.4f, 8.8f };
        CGContextBeginPath(ctx);
        for (int i = 0; i < 16; i++) {
            double ang = -M_PI / 2.0 + i * (M_PI / 8.0);
            CGFloat r = (i & 1) ? 4.3f * s : kRadOut[i >> 1] * s;
            CGFloat x = 12.0 * s + (CGFloat)(std::cos(ang) * r);
            CGFloat y = 12.0 * s + (CGFloat)(std::sin(ang) * r);
            if (i == 0) CGContextMoveToPoint(ctx, x, y);
            else CGContextAddLineToPoint(ctx, x, y);
        }
        CGContextClosePath(ctx);
        if (solid) {
            CGContextFillPath(ctx);
            CGContextSetGrayFillColor(ctx, 0.0, 1.0);
            CGContextFillEllipseInRect(ctx, CGRectMake(9.6 * s, 9.6 * s, 4.8 * s, 4.8 * s));
        } else {
            CGContextStrokePath(ctx);
        }
        break;
    }
    case 25: { // BOMB (Explosion type)
        CGRect body = CGRectMake(3.6 * s, 8.4 * s, 12.6 * s, 12.6 * s);
        if (solid) {
            CGContextFillEllipseInRect(ctx, body);
            // Subtle curved highlight glint cut out on upper-left of sphere
            CGContextSetGrayStrokeColor(ctx, 0.0, 1.0);
            CGContextSetLineWidth(ctx, 1.55 * s);
            CGContextBeginPath(ctx);
            CGContextAddArc(ctx, 9.9 * s, 14.7 * s, 3.6 * s, 1.05 * M_PI, 1.42 * M_PI, 0);
            CGContextStrokePath(ctx);
            CGContextSetGrayStrokeColor(ctx, 1.0, 1.0);
        } else {
            CGContextStrokeEllipseInRect(ctx, body);
        }
        // Small cap collar at top-right of bomb
        CGContextSetLineWidth(ctx, (solid ? 2.4 : 1.9) * s);
        CGContextBeginPath(ctx);
        CGContextMoveToPoint(ctx, 13.0 * s, 8.6 * s);
        CGContextAddLineToPoint(ctx, 15.6 * s, 11.2 * s);
        CGContextStrokePath(ctx);
        // Curved fuse
        CGContextSetLineWidth(ctx, (solid ? 1.9 : 1.55) * s);
        CGContextBeginPath(ctx);
        CGContextMoveToPoint(ctx, 14.4 * s, 9.8 * s);
        CGContextAddQuadCurveToPoint(ctx, 16.0 * s, 6.2 * s, 18.6 * s, 5.4 * s);
        CGContextStrokePath(ctx);
        // Crisp 3-ray diagonal spark at fuse tip (unmistakably lit fuse!)
        CGContextSetLineWidth(ctx, 1.45 * s);
        CGContextBeginPath(ctx);
        CGContextMoveToPoint(ctx, 18.0 * s, 2.8 * s); CGContextAddLineToPoint(ctx, 18.6 * s, 4.4 * s);
        CGContextMoveToPoint(ctx, 21.0 * s, 3.4 * s); CGContextAddLineToPoint(ctx, 19.6 * s, 4.8 * s);
        CGContextMoveToPoint(ctx, 21.4 * s, 6.6 * s); CGContextAddLineToPoint(ctx, 19.8 * s, 6.0 * s);
        CGContextStrokePath(ctx);
        break;
    }
    case 26: { // FLAME (Explode nearby vehicles)
        CGContextBeginPath(ctx);
        CGContextMoveToPoint(ctx, 12.0 * s, 20.8 * s);
        CGContextAddCurveToPoint(ctx, 6.4 * s, 20.8 * s, 4.6 * s, 16.0 * s, 5.8 * s, 12.0 * s);
        CGContextAddCurveToPoint(ctx, 6.6 * s, 9.2 * s, 8.8 * s, 8.2 * s, 9.0 * s, 6.0 * s);
        CGContextAddCurveToPoint(ctx, 9.2 * s, 4.6 * s, 10.4 * s, 3.4 * s, 12.0 * s, 2.8 * s);
        CGContextAddCurveToPoint(ctx, 14.6 * s, 5.2 * s, 15.8 * s, 7.6 * s, 15.2 * s, 10.2 * s);
        CGContextAddCurveToPoint(ctx, 16.8 * s, 9.4 * s, 17.6 * s, 8.2 * s, 17.8 * s, 7.6 * s);
        CGContextAddCurveToPoint(ctx, 19.8 * s, 11.4 * s, 19.2 * s, 20.8 * s, 12.0 * s, 20.8 * s);
        CGContextClosePath(ctx);
        if (solid) {
            CGContextFillPath(ctx);
            // Cut out bright inner flame core
            CGContextSetGrayFillColor(ctx, 0.0, 1.0);
            CGContextBeginPath(ctx);
            CGContextMoveToPoint(ctx, 12.0 * s, 18.6 * s);
            CGContextAddCurveToPoint(ctx, 9.4 * s, 18.6 * s, 8.8 * s, 15.8 * s, 10.4 * s, 13.4 * s);
            CGContextAddCurveToPoint(ctx, 11.4 * s, 12.0 * s, 12.0 * s, 11.0 * s, 12.2 * s, 10.2 * s);
            CGContextAddCurveToPoint(ctx, 14.6 * s, 13.0 * s, 14.8 * s, 18.6 * s, 12.0 * s, 18.6 * s);
            CGContextClosePath(ctx);
            CGContextFillPath(ctx);
        } else {
            CGContextStrokePath(ctx);
        }
        break;
    }
    case 27: { // METEOR (Meteor shower — falling fireball + trails)
        CGRect ball = CGRectMake(3.6 * s, 12.0 * s, 8.4 * s, 8.4 * s);
        if (solid) {
            CGContextFillEllipseInRect(ctx, ball);
            CGContextSetGrayFillColor(ctx, 0.0, 1.0);
            CGContextFillEllipseInRect(ctx, CGRectMake(5.8 * s, 14.4 * s, 2.2 * s, 2.2 * s));
            CGContextFillEllipseInRect(ctx, CGRectMake(8.6 * s, 16.8 * s, 1.6 * s, 1.6 * s));
        } else {
            CGContextStrokeEllipseInRect(ctx, ball);
        }
        CGContextSetLineWidth(ctx, (solid ? 2.1 : 1.65) * s);
        CGContextBeginPath(ctx);
        CGContextMoveToPoint(ctx, 11.6 * s, 12.4 * s); CGContextAddLineToPoint(ctx, 20.4 * s, 3.6 * s);
        CGContextMoveToPoint(ctx, 8.4 * s, 9.6 * s);   CGContextAddLineToPoint(ctx, 15.2 * s, 2.8 * s);
        CGContextMoveToPoint(ctx, 14.4 * s, 15.6 * s); CGContextAddLineToPoint(ctx, 21.2 * s, 8.8 * s);
        CGContextStrokePath(ctx);
        break;
    }
    case 28: { // VORTEX (Black hole vehicles — swirling gravity spiral)
        CGContextSetLineWidth(ctx, (solid ? 2.1 : 1.65) * s);
        for (int arm = 0; arm < 2; arm++) {
            CGContextBeginPath(ctx);
            for (int k = 0; k <= 24; k++) {
                double t = k / 24.0;
                double ang = arm * M_PI + t * 1.48 * M_PI - 0.35;
                CGFloat rad = (CGFloat)(2.4 + t * 7.2) * s;
                CGFloat x = 12.0 * s + (CGFloat)(std::cos(ang) * rad);
                CGFloat y = 12.0 * s + (CGFloat)(std::sin(ang) * rad);
                if (k == 0) CGContextMoveToPoint(ctx, x, y);
                else CGContextAddLineToPoint(ctx, x, y);
            }
            CGContextStrokePath(ctx);
        }
        CGContextFillEllipseInRect(ctx, CGRectMake(9.8 * s, 9.8 * s, 4.4 * s, 4.4 * s));
        break;
    }
    case 29: { // CLONE (Spawn player clone — dual overlapping silhouettes)
        if (solid) {
            // Back clone
            CGContextFillEllipseInRect(ctx, CGRectMake(12.6 * s, 5.2 * s, 5.8 * s, 5.8 * s));
            CGContextBeginPath(ctx);
            CGContextMoveToPoint(ctx, 14.6 * s, 19.6 * s);
            CGContextAddQuadCurveToPoint(ctx, 15.4 * s, 13.0 * s, 21.2 * s, 19.6 * s);
            CGContextClosePath(ctx);
            CGContextFillPath(ctx);
            // Cutout halo behind front figure
            CGContextSetGrayFillColor(ctx, 0.0, 1.0);
            CGContextFillEllipseInRect(ctx, CGRectMake(4.8 * s, 3.6 * s, 8.4 * s, 8.4 * s));
            CGContextBeginPath(ctx);
            CGContextMoveToPoint(ctx, 2.2 * s, 20.6 * s);
            CGContextAddQuadCurveToPoint(ctx, 9.0 * s, 11.4 * s, 15.8 * s, 20.6 * s);
            CGContextClosePath(ctx);
            CGContextFillPath(ctx);
            // Front player
            CGContextSetGrayFillColor(ctx, 1.0, 1.0);
            CGContextFillEllipseInRect(ctx, CGRectMake(5.8 * s, 4.6 * s, 6.4 * s, 6.4 * s));
            CGContextBeginPath(ctx);
            CGContextMoveToPoint(ctx, 3.0 * s, 19.8 * s);
            CGContextAddQuadCurveToPoint(ctx, 9.0 * s, 12.6 * s, 15.0 * s, 19.8 * s);
            CGContextClosePath(ctx);
            CGContextFillPath(ctx);
        } else {
            // Front player
            CGContextStrokeEllipseInRect(ctx, CGRectMake(5.8 * s, 4.6 * s, 6.2 * s, 6.2 * s));
            CGContextBeginPath(ctx);
            CGContextMoveToPoint(ctx, 3.2 * s, 19.8 * s);
            CGContextAddQuadCurveToPoint(ctx, 3.2 * s, 14.0 * s, 9.0 * s, 14.0 * s);
            CGContextAddQuadCurveToPoint(ctx, 14.8 * s, 14.0 * s, 14.8 * s, 19.8 * s);
            CGContextStrokePath(ctx);
            // Back clone peeking cleanly on right
            CGContextStrokeEllipseInRect(ctx, CGRectMake(13.8 * s, 5.4 * s, 5.0 * s, 5.0 * s));
            CGContextBeginPath(ctx);
            CGContextMoveToPoint(ctx, 16.0 * s, 13.8 * s);
            CGContextAddQuadCurveToPoint(ctx, 20.8 * s, 14.2 * s, 20.8 * s, 19.8 * s);
            CGContextStrokePath(ctx);
        }
        break;
    }
    case 30: { // GRID (Browse by Class — 2x2 rounded tiles)
        CGFloat pos[4][2] = { { 4.0f, 4.0f }, { 13.4f, 4.0f }, { 4.0f, 13.4f }, { 13.4f, 13.4f } };
        for (int i = 0; i < 4; i++) {
            CGPathRef p = CGPathCreateWithRoundedRect(
                CGRectMake(pos[i][0] * s, pos[i][1] * s, 6.6 * s, 6.6 * s), 1.5 * s, 1.5 * s, nullptr);
            CGContextAddPath(ctx, p);
            if (solid) CGContextFillPath(ctx);
            else CGContextStrokePath(ctx);
            CGPathRelease(p);
        }
        break;
    }
    case 31: { // LIST (All Vehicles A-Z — catalog lines)
        if (solid) CGContextSetLineWidth(ctx, 2.2 * s);
        CGFloat ys[3] = { 6.6f, 12.0f, 17.4f };
        for (int i = 0; i < 3; i++) {
            CGContextFillEllipseInRect(ctx, CGRectMake(3.6 * s, (ys[i] - 1.3f) * s, 2.6 * s, 2.6 * s));
            CGContextBeginPath(ctx);
            CGContextMoveToPoint(ctx, 8.8 * s, ys[i] * s);
            CGContextAddLineToPoint(ctx, 20.0 * s, ys[i] * s);
            CGContextStrokePath(ctx);
        }
        break;
    }
    case 32: { // SWAP (Replace previous spawn — opposing arrows)
        if (solid) CGContextSetLineWidth(ctx, 2.15 * s);
        CGContextBeginPath(ctx);
        CGContextMoveToPoint(ctx, 4.6 * s, 8.2 * s);  CGContextAddLineToPoint(ctx, 19.4 * s, 8.2 * s);
        CGContextMoveToPoint(ctx, 15.6 * s, 4.6 * s); CGContextAddLineToPoint(ctx, 19.4 * s, 8.2 * s);
        CGContextAddLineToPoint(ctx, 15.6 * s, 11.8 * s);
        CGContextMoveToPoint(ctx, 19.4 * s, 15.8 * s); CGContextAddLineToPoint(ctx, 4.6 * s, 15.8 * s);
        CGContextMoveToPoint(ctx, 8.4 * s, 12.2 * s);  CGContextAddLineToPoint(ctx, 4.6 * s, 15.8 * s);
        CGContextAddLineToPoint(ctx, 8.4 * s, 19.4 * s);
        CGContextStrokePath(ctx);
        break;
    }
    case 33: { // GEAR (Auto repair car — 8-tooth precision cog)
        CGContextBeginPath(ctx);
        const int teeth = 8;
        for (int i = 0; i < teeth * 4; i++) {
            double ang = (i * 2.0 * M_PI) / (teeth * 4);
            int phase = i & 3;
            CGFloat r = (phase == 0 || phase == 1) ? 9.2f * s : 6.7f * s;
            CGFloat x = 12.0 * s + (CGFloat)(std::cos(ang) * r);
            CGFloat y = 12.0 * s + (CGFloat)(std::sin(ang) * r);
            if (i == 0) CGContextMoveToPoint(ctx, x, y);
            else CGContextAddLineToPoint(ctx, x, y);
        }
        CGContextClosePath(ctx);
        if (solid) {
            CGContextFillPath(ctx);
            CGContextSetGrayFillColor(ctx, 0.0, 1.0);
            CGContextFillEllipseInRect(ctx, CGRectMake(8.8 * s, 8.8 * s, 6.4 * s, 6.4 * s));
        } else {
            CGContextStrokePath(ctx);
            CGContextStrokeEllipseInRect(ctx, CGRectMake(9.0 * s, 9.0 * s, 6.0 * s, 6.0 * s));
        }
        break;
    }
    case 34: { // STOP (Instant stop — octagon stop badge)
        CGContextBeginPath(ctx);
        for (int i = 0; i < 8; i++) {
            double ang = (M_PI / 8.0) + i * (M_PI / 4.0);
            CGFloat x = 12.0 * s + (CGFloat)(std::cos(ang) * 9.2 * s);
            CGFloat y = 12.0 * s + (CGFloat)(std::sin(ang) * 9.2 * s);
            if (i == 0) CGContextMoveToPoint(ctx, x, y);
            else CGContextAddLineToPoint(ctx, x, y);
        }
        CGContextClosePath(ctx);
        if (solid) {
            CGContextFillPath(ctx);
            CGContextSetGrayFillColor(ctx, 0.0, 1.0);
            CGContextFillRect(ctx, CGRectMake(8.8 * s, 8.8 * s, 6.4 * s, 6.4 * s));
        } else {
            CGContextStrokePath(ctx);
            CGContextFillRect(ctx, CGRectMake(9.2 * s, 9.2 * s, 5.6 * s, 5.6 * s));
        }
        break;
    }
    case 35: { // POWER (Engine on — ignition power symbol)
        if (solid) CGContextSetLineWidth(ctx, 2.25 * s);
        CGContextBeginPath(ctx);
        CGContextAddArc(ctx, 12.0 * s, 12.8 * s, 7.2 * s, -0.26 * M_PI, 1.26 * M_PI, 0);
        CGContextStrokePath(ctx);
        CGContextBeginPath(ctx);
        CGContextMoveToPoint(ctx, 12.0 * s, 3.6 * s);
        CGContextAddLineToPoint(ctx, 12.0 * s, 11.4 * s);
        CGContextStrokePath(ctx);
        break;
    }
    case 36: { // POWER_OFF (Engine off — slashed ignition symbol)
        if (solid) CGContextSetLineWidth(ctx, 2.2 * s);
        CGContextBeginPath(ctx);
        CGContextAddArc(ctx, 12.0 * s, 12.8 * s, 7.2 * s, -0.26 * M_PI, 1.26 * M_PI, 0);
        CGContextStrokePath(ctx);
        CGContextBeginPath(ctx);
        CGContextMoveToPoint(ctx, 12.0 * s, 3.6 * s);
        CGContextAddLineToPoint(ctx, 12.0 * s, 11.4 * s);
        CGContextStrokePath(ctx);
        CGContextSetGrayStrokeColor(ctx, 0.0, 1.0);
        CGContextSetLineWidth(ctx, 3.8 * s);
        CGContextBeginPath(ctx);
        CGContextMoveToPoint(ctx, 3.8 * s, 3.8 * s); CGContextAddLineToPoint(ctx, 20.2 * s, 20.2 * s);
        CGContextStrokePath(ctx);
        CGContextSetGrayStrokeColor(ctx, 1.0, 1.0);
        CGContextSetLineWidth(ctx, (solid ? 2.15 : 1.75) * s);
        CGContextBeginPath(ctx);
        CGContextMoveToPoint(ctx, 4.0 * s, 4.0 * s); CGContextAddLineToPoint(ctx, 20.0 * s, 20.0 * s);
        CGContextStrokePath(ctx);
        break;
    }
    case 37: { // SNOWFLAKE (Freeze time — 6-spoke crystal)
        if (solid) CGContextSetLineWidth(ctx, 2.0 * s);
        for (int i = 0; i < 6; i++) {
            double ang = i * (M_PI / 3.0);
            CGFloat dx = (CGFloat)std::cos(ang), dy = (CGFloat)std::sin(ang);
            CGContextBeginPath(ctx);
            CGContextMoveToPoint(ctx, 12.0 * s, 12.0 * s);
            CGContextAddLineToPoint(ctx, (12.0f + dx * 8.6f) * s, (12.0f + dy * 8.6f) * s);
            // Tiny crystal barb
            CGFloat bx = 12.0f + dx * 5.4f, by = 12.0f + dy * 5.4f;
            double b1 = ang + 0.68, b2 = ang - 0.68;
            CGContextMoveToPoint(ctx, (bx + (CGFloat)std::cos(b1) * 2.5f) * s, (by + (CGFloat)std::sin(b1) * 2.5f) * s);
            CGContextAddLineToPoint(ctx, bx * s, by * s);
            CGContextAddLineToPoint(ctx, (bx + (CGFloat)std::cos(b2) * 2.5f) * s, (by + (CGFloat)std::sin(b2) * 2.5f) * s);
            CGContextStrokePath(ctx);
        }
        break;
    }
    case 38: { // COMPASS (Warp to saved spot)
        if (solid) {
            CGContextFillEllipseInRect(ctx, CGRectMake(3.4 * s, 3.4 * s, 17.2 * s, 17.2 * s));
            CGContextSetGrayFillColor(ctx, 0.0, 1.0);
            CGContextBeginPath(ctx);
            CGContextMoveToPoint(ctx, 16.4 * s, 7.6 * s);
            CGContextAddLineToPoint(ctx, 13.8 * s, 13.8 * s);
            CGContextAddLineToPoint(ctx, 7.6 * s, 16.4 * s);
            CGContextAddLineToPoint(ctx, 10.2 * s, 10.2 * s);
            CGContextClosePath(ctx);
            CGContextFillPath(ctx);
            CGContextSetGrayFillColor(ctx, 1.0, 1.0);
            CGContextFillEllipseInRect(ctx, CGRectMake(10.8 * s, 10.8 * s, 2.4 * s, 2.4 * s));
        } else {
            CGContextStrokeEllipseInRect(ctx, CGRectMake(3.6 * s, 3.6 * s, 16.8 * s, 16.8 * s));
            CGContextBeginPath(ctx);
            CGContextMoveToPoint(ctx, 16.2 * s, 7.8 * s);
            CGContextAddLineToPoint(ctx, 13.6 * s, 13.6 * s);
            CGContextAddLineToPoint(ctx, 7.8 * s, 16.2 * s);
            CGContextAddLineToPoint(ctx, 10.4 * s, 10.4 * s);
            CGContextClosePath(ctx);
            CGContextStrokePath(ctx);
        }
        break;
    }
    case 39: { // ARROW_FWD (Teleport forward 5 m — warp arrow through portal line)
        if (solid) CGContextSetLineWidth(ctx, 2.2 * s);
        CGContextBeginPath(ctx);
        CGContextMoveToPoint(ctx, 3.6 * s, 12.0 * s);  CGContextAddLineToPoint(ctx, 16.4 * s, 12.0 * s);
        CGContextMoveToPoint(ctx, 11.6 * s, 7.2 * s);  CGContextAddLineToPoint(ctx, 16.4 * s, 12.0 * s);
        CGContextAddLineToPoint(ctx, 11.6 * s, 16.8 * s);
        // Vertical portal/wall line on right
        CGContextMoveToPoint(ctx, 20.2 * s, 5.2 * s);  CGContextAddLineToPoint(ctx, 20.2 * s, 18.8 * s);
        CGContextStrokePath(ctx);
        break;
    }
    case 40: { // ARROW_UP (Teleport up 50 m — vertical sky-warp to altitude bar)
        if (solid) CGContextSetLineWidth(ctx, 2.2 * s);
        CGContextBeginPath(ctx);
        CGContextMoveToPoint(ctx, 5.2 * s, 4.0 * s);   CGContextAddLineToPoint(ctx, 18.8 * s, 4.0 * s);
        CGContextMoveToPoint(ctx, 12.0 * s, 20.4 * s); CGContextAddLineToPoint(ctx, 12.0 * s, 7.6 * s);
        CGContextMoveToPoint(ctx, 7.2 * s, 12.4 * s);  CGContextAddLineToPoint(ctx, 12.0 * s, 7.6 * s);
        CGContextAddLineToPoint(ctx, 16.8 * s, 12.4 * s);
        CGContextStrokePath(ctx);
        break;
    }
    case 41: { // SUPERCAR (Super & Hyper — low wedge exotic side profile + spoiler)
        CGContextBeginPath(ctx);
        CGContextMoveToPoint(ctx, 2.4 * s, 15.6 * s);
        CGContextAddLineToPoint(ctx, 3.0 * s, 12.8 * s);
        CGContextAddLineToPoint(ctx, 7.8 * s, 11.4 * s);
        CGContextAddLineToPoint(ctx, 12.6 * s, 8.2 * s);
        CGContextAddLineToPoint(ctx, 17.6 * s, 8.6 * s);
        CGContextAddLineToPoint(ctx, 20.2 * s, 11.4 * s);
        CGContextAddLineToPoint(ctx, 21.6 * s, 11.4 * s);
        CGContextAddLineToPoint(ctx, 21.6 * s, 15.6 * s);
        CGContextClosePath(ctx);
        if (solid) {
            CGContextFillPath(ctx);
            // Spoiler fin
            CGContextSetLineWidth(ctx, 1.8 * s);
            CGContextBeginPath(ctx);
            CGContextMoveToPoint(ctx, 19.6 * s, 11.0 * s); CGContextAddLineToPoint(ctx, 21.4 * s, 8.8 * s);
            CGContextMoveToPoint(ctx, 19.8 * s, 8.8 * s);  CGContextAddLineToPoint(ctx, 22.0 * s, 8.8 * s);
            CGContextStrokePath(ctx);
            // Cut out cockpit window + wheel arches
            CGContextSetGrayFillColor(ctx, 0.0, 1.0);
            CGContextBeginPath(ctx);
            CGContextMoveToPoint(ctx, 9.6 * s, 11.5 * s);
            CGContextAddLineToPoint(ctx, 13.0 * s, 9.4 * s);
            CGContextAddLineToPoint(ctx, 16.4 * s, 9.6 * s);
            CGContextAddLineToPoint(ctx, 17.2 * s, 11.5 * s);
            CGContextClosePath(ctx);
            CGContextFillPath(ctx);
            CGContextFillEllipseInRect(ctx, CGRectMake(4.3 * s, 13.0 * s, 4.8 * s, 4.8 * s));
            CGContextFillEllipseInRect(ctx, CGRectMake(15.2 * s, 13.0 * s, 4.8 * s, 4.8 * s));
            CGContextSetGrayFillColor(ctx, 1.0, 1.0);
            CGContextFillEllipseInRect(ctx, CGRectMake(5.1 * s, 13.8 * s, 3.2 * s, 3.2 * s));
            CGContextFillEllipseInRect(ctx, CGRectMake(16.0 * s, 13.8 * s, 3.2 * s, 3.2 * s));
        } else {
            CGContextStrokePath(ctx);
            CGContextBeginPath(ctx);
            CGContextMoveToPoint(ctx, 19.8 * s, 11.2 * s); CGContextAddLineToPoint(ctx, 21.2 * s, 8.8 * s);
            CGContextMoveToPoint(ctx, 19.6 * s, 8.8 * s);  CGContextAddLineToPoint(ctx, 22.0 * s, 8.8 * s);
            CGContextStrokePath(ctx);
            CGContextSetGrayFillColor(ctx, 0.0, 1.0);
            CGContextFillEllipseInRect(ctx, CGRectMake(4.8 * s, 13.4 * s, 3.8 * s, 3.8 * s));
            CGContextFillEllipseInRect(ctx, CGRectMake(15.6 * s, 13.4 * s, 3.8 * s, 3.8 * s));
            CGContextSetGrayFillColor(ctx, 1.0, 1.0);
            CGContextStrokeEllipseInRect(ctx, CGRectMake(4.8 * s, 13.4 * s, 3.8 * s, 3.8 * s));
            CGContextStrokeEllipseInRect(ctx, CGRectMake(15.6 * s, 13.4 * s, 3.8 * s, 3.8 * s));
        }
        break;
    }
    case 42: { // MUSCLE (Muscle — wide classic fastback with hood blower)
        CGContextBeginPath(ctx);
        CGContextMoveToPoint(ctx, 2.6 * s, 15.8 * s);
        CGContextAddLineToPoint(ctx, 2.8 * s, 11.4 * s);
        CGContextAddLineToPoint(ctx, 9.6 * s, 11.0 * s);
        CGContextAddLineToPoint(ctx, 11.8 * s, 7.6 * s);
        CGContextAddLineToPoint(ctx, 16.6 * s, 7.6 * s);
        CGContextAddLineToPoint(ctx, 21.0 * s, 11.2 * s);
        CGContextAddLineToPoint(ctx, 21.4 * s, 15.8 * s);
        CGContextClosePath(ctx);
        if (solid) {
            CGContextFillPath(ctx);
            // Hood scoop
            CGContextFillRect(ctx, CGRectMake(4.8 * s, 9.2 * s, 3.4 * s, 2.2 * s));
            CGContextSetGrayFillColor(ctx, 0.0, 1.0);
            CGContextBeginPath(ctx);
            CGContextMoveToPoint(ctx, 11.2 * s, 11.2 * s);
            CGContextAddLineToPoint(ctx, 12.6 * s, 9.0 * s);
            CGContextAddLineToPoint(ctx, 16.2 * s, 9.0 * s);
            CGContextAddLineToPoint(ctx, 18.6 * s, 11.2 * s);
            CGContextClosePath(ctx);
            CGContextFillPath(ctx);
            CGContextFillEllipseInRect(ctx, CGRectMake(4.4 * s, 13.0 * s, 5.0 * s, 5.0 * s));
            CGContextFillEllipseInRect(ctx, CGRectMake(14.8 * s, 13.0 * s, 5.0 * s, 5.0 * s));
            CGContextSetGrayFillColor(ctx, 1.0, 1.0);
            CGContextFillEllipseInRect(ctx, CGRectMake(5.2 * s, 13.8 * s, 3.4 * s, 3.4 * s));
            CGContextFillEllipseInRect(ctx, CGRectMake(15.6 * s, 13.8 * s, 3.4 * s, 3.4 * s));
        } else {
            CGContextStrokePath(ctx);
            CGContextStrokeRect(ctx, CGRectMake(5.0 * s, 9.2 * s, 3.2 * s, 1.8 * s));
            CGContextSetGrayFillColor(ctx, 0.0, 1.0);
            CGContextFillEllipseInRect(ctx, CGRectMake(4.8 * s, 13.4 * s, 4.0 * s, 4.0 * s));
            CGContextFillEllipseInRect(ctx, CGRectMake(15.2 * s, 13.4 * s, 4.0 * s, 4.0 * s));
            CGContextSetGrayFillColor(ctx, 1.0, 1.0);
            CGContextStrokeEllipseInRect(ctx, CGRectMake(4.8 * s, 13.4 * s, 4.0 * s, 4.0 * s));
            CGContextStrokeEllipseInRect(ctx, CGRectMake(15.2 * s, 13.4 * s, 4.0 * s, 4.0 * s));
        }
        break;
    }
    case 43: { // SEDAN (Classics & Sedans — balanced 3-box classic side profile)
        CGContextBeginPath(ctx);
        CGContextMoveToPoint(ctx, 2.6 * s, 15.8 * s);
        CGContextAddLineToPoint(ctx, 2.8 * s, 11.6 * s);
        CGContextAddLineToPoint(ctx, 7.2 * s, 11.2 * s);
        CGContextAddLineToPoint(ctx, 9.2 * s, 7.4 * s);
        CGContextAddLineToPoint(ctx, 16.0 * s, 7.4 * s);
        CGContextAddLineToPoint(ctx, 17.8 * s, 11.2 * s);
        CGContextAddLineToPoint(ctx, 21.4 * s, 11.6 * s);
        CGContextAddLineToPoint(ctx, 21.4 * s, 15.8 * s);
        CGContextClosePath(ctx);
        if (solid) {
            CGContextFillPath(ctx);
            CGContextSetGrayFillColor(ctx, 0.0, 1.0);
            CGContextFillRect(ctx, CGRectMake(9.6 * s, 8.8 * s, 5.8 * s, 2.4 * s));
            CGContextFillEllipseInRect(ctx, CGRectMake(4.4 * s, 13.0 * s, 4.8 * s, 4.8 * s));
            CGContextFillEllipseInRect(ctx, CGRectMake(14.8 * s, 13.0 * s, 4.8 * s, 4.8 * s));
            CGContextSetGrayFillColor(ctx, 1.0, 1.0);
            CGContextFillEllipseInRect(ctx, CGRectMake(5.2 * s, 13.8 * s, 3.2 * s, 3.2 * s));
            CGContextFillEllipseInRect(ctx, CGRectMake(15.6 * s, 13.8 * s, 3.2 * s, 3.2 * s));
        } else {
            CGContextStrokePath(ctx);
            CGContextSetGrayFillColor(ctx, 0.0, 1.0);
            CGContextFillEllipseInRect(ctx, CGRectMake(4.8 * s, 13.4 * s, 3.8 * s, 3.8 * s));
            CGContextFillEllipseInRect(ctx, CGRectMake(15.2 * s, 13.4 * s, 3.8 * s, 3.8 * s));
            CGContextSetGrayFillColor(ctx, 1.0, 1.0);
            CGContextStrokeEllipseInRect(ctx, CGRectMake(4.8 * s, 13.4 * s, 3.8 * s, 3.8 * s));
            CGContextStrokeEllipseInRect(ctx, CGRectMake(15.2 * s, 13.4 * s, 3.8 * s, 3.8 * s));
        }
        break;
    }
    case 44: { // SUV (SUVs & Pickups — high cab + pickup bed)
        CGContextBeginPath(ctx);
        CGContextMoveToPoint(ctx, 2.4 * s, 15.8 * s);
        CGContextAddLineToPoint(ctx, 2.6 * s, 10.6 * s);
        CGContextAddLineToPoint(ctx, 7.0 * s, 10.4 * s);
        CGContextAddLineToPoint(ctx, 8.4 * s, 6.4 * s);
        CGContextAddLineToPoint(ctx, 14.4 * s, 6.4 * s);
        CGContextAddLineToPoint(ctx, 14.4 * s, 11.2 * s);
        CGContextAddLineToPoint(ctx, 21.6 * s, 11.2 * s);
        CGContextAddLineToPoint(ctx, 21.6 * s, 15.8 * s);
        CGContextClosePath(ctx);
        if (solid) {
            CGContextFillPath(ctx);
            CGContextSetGrayFillColor(ctx, 0.0, 1.0);
            CGContextFillRect(ctx, CGRectMake(8.8 * s, 7.8 * s, 4.4 * s, 3.2 * s));
            CGContextFillEllipseInRect(ctx, CGRectMake(4.0 * s, 12.8 * s, 5.4 * s, 5.4 * s));
            CGContextFillEllipseInRect(ctx, CGRectMake(14.8 * s, 12.8 * s, 5.4 * s, 5.4 * s));
            CGContextSetGrayFillColor(ctx, 1.0, 1.0);
            CGContextFillEllipseInRect(ctx, CGRectMake(4.9 * s, 13.7 * s, 3.6 * s, 3.6 * s));
            CGContextFillEllipseInRect(ctx, CGRectMake(15.7 * s, 13.7 * s, 3.6 * s, 3.6 * s));
        } else {
            CGContextStrokePath(ctx);
            CGContextSetGrayFillColor(ctx, 0.0, 1.0);
            CGContextFillEllipseInRect(ctx, CGRectMake(4.4 * s, 13.2 * s, 4.4 * s, 4.4 * s));
            CGContextFillEllipseInRect(ctx, CGRectMake(15.2 * s, 13.2 * s, 4.4 * s, 4.4 * s));
            CGContextSetGrayFillColor(ctx, 1.0, 1.0);
            CGContextStrokeEllipseInRect(ctx, CGRectMake(4.4 * s, 13.2 * s, 4.4 * s, 4.4 * s));
            CGContextStrokeEllipseInRect(ctx, CGRectMake(15.2 * s, 13.2 * s, 4.4 * s, 4.4 * s));
        }
        break;
    }
    case 45: { // OFFROAD (Off-Road & Buggies — knobby off-road tire)
        CGContextBeginPath(ctx);
        const int lugs = 10;
        for (int i = 0; i < lugs * 4; i++) {
            double ang = (i * 2.0 * M_PI) / (lugs * 4);
            int ph = i & 3;
            CGFloat r = (ph == 0 || ph == 1) ? 9.4f * s : 7.8f * s;
            CGFloat x = 12.0 * s + (CGFloat)(std::cos(ang) * r);
            CGFloat y = 12.0 * s + (CGFloat)(std::sin(ang) * r);
            if (i == 0) CGContextMoveToPoint(ctx, x, y);
            else CGContextAddLineToPoint(ctx, x, y);
        }
        CGContextClosePath(ctx);
        if (solid) {
            CGContextFillPath(ctx);
            CGContextSetGrayFillColor(ctx, 0.0, 1.0);
            CGContextFillEllipseInRect(ctx, CGRectMake(7.2 * s, 7.2 * s, 9.6 * s, 9.6 * s));
            CGContextSetGrayFillColor(ctx, 1.0, 1.0);
            CGContextFillEllipseInRect(ctx, CGRectMake(9.8 * s, 9.8 * s, 4.4 * s, 4.4 * s));
        } else {
            CGContextStrokePath(ctx);
            CGContextStrokeEllipseInRect(ctx, CGRectMake(7.4 * s, 7.4 * s, 9.2 * s, 9.2 * s));
            CGContextFillEllipseInRect(ctx, CGRectMake(10.4 * s, 10.4 * s, 3.2 * s, 3.2 * s));
        }
        break;
    }
    case 46: { // BIKE (Motorcycles & Bikes — crisp motorcycle side silhouette)
        if (solid) CGContextSetLineWidth(ctx, 2.2 * s);
        // Two wheels
        CGRect wL = CGRectMake(2.8 * s, 12.8 * s, 6.4 * s, 6.4 * s);
        CGRect wR = CGRectMake(14.8 * s, 12.8 * s, 6.4 * s, 6.4 * s);
        if (solid) {
            CGContextFillEllipseInRect(ctx, wL);
            CGContextFillEllipseInRect(ctx, wR);
            CGContextSetGrayFillColor(ctx, 0.0, 1.0);
            CGContextFillEllipseInRect(ctx, CGRectMake(4.6 * s, 14.6 * s, 2.8 * s, 2.8 * s));
            CGContextFillEllipseInRect(ctx, CGRectMake(16.6 * s, 14.6 * s, 2.8 * s, 2.8 * s));
            CGContextSetGrayFillColor(ctx, 1.0, 1.0);
        } else {
            CGContextStrokeEllipseInRect(ctx, wL);
            CGContextStrokeEllipseInRect(ctx, wR);
        }
        // Frame, seat & front fork
        CGContextBeginPath(ctx);
        CGContextMoveToPoint(ctx, 6.0 * s, 16.0 * s);
        CGContextAddLineToPoint(ctx, 11.4 * s, 14.8 * s);
        CGContextAddLineToPoint(ctx, 14.8 * s, 8.8 * s);
        CGContextAddLineToPoint(ctx, 18.0 * s, 16.0 * s);
        // Handlebar & tank
        CGContextMoveToPoint(ctx, 13.0 * s, 6.8 * s);
        CGContextAddLineToPoint(ctx, 15.6 * s, 6.8 * s);
        CGContextMoveToPoint(ctx, 6.6 * s, 10.4 * s);
        CGContextAddLineToPoint(ctx, 14.6 * s, 9.6 * s);
        CGContextStrokePath(ctx);
        break;
    }
    case 47: { // AIRCRAFT (Aircraft & Helis — sleek jet airplane)
        CGContextBeginPath(ctx);
        CGContextMoveToPoint(ctx, 12.0 * s, 2.4 * s);
        CGContextAddLineToPoint(ctx, 14.0 * s, 8.4 * s);
        CGContextAddLineToPoint(ctx, 21.4 * s, 13.0 * s);
        CGContextAddLineToPoint(ctx, 21.4 * s, 15.2 * s);
        CGContextAddLineToPoint(ctx, 13.8 * s, 13.2 * s);
        CGContextAddLineToPoint(ctx, 13.6 * s, 18.0 * s);
        CGContextAddLineToPoint(ctx, 16.4 * s, 19.8 * s);
        CGContextAddLineToPoint(ctx, 16.4 * s, 21.4 * s);
        CGContextAddLineToPoint(ctx, 12.0 * s, 20.2 * s);
        CGContextAddLineToPoint(ctx, 7.6 * s, 21.4 * s);
        CGContextAddLineToPoint(ctx, 7.6 * s, 19.8 * s);
        CGContextAddLineToPoint(ctx, 10.4 * s, 18.0 * s);
        CGContextAddLineToPoint(ctx, 10.2 * s, 13.2 * s);
        CGContextAddLineToPoint(ctx, 2.6 * s, 15.2 * s);
        CGContextAddLineToPoint(ctx, 2.6 * s, 13.0 * s);
        CGContextAddLineToPoint(ctx, 10.0 * s, 8.4 * s);
        CGContextClosePath(ctx);
        if (solid) CGContextFillPath(ctx);
        else CGContextStrokePath(ctx);
        break;
    }
    case 48: { // BOAT (Boats & Airboats — speedboat hull over wave)
        CGContextBeginPath(ctx);
        CGContextMoveToPoint(ctx, 3.2 * s, 12.2 * s);
        CGContextAddLineToPoint(ctx, 21.0 * s, 11.4 * s);
        CGContextAddLineToPoint(ctx, 18.0 * s, 16.2 * s);
        CGContextAddLineToPoint(ctx, 5.2 * s, 16.2 * s);
        CGContextClosePath(ctx);
        if (solid) CGContextFillPath(ctx);
        else CGContextStrokePath(ctx);
        // Cabin windshield
        CGContextBeginPath(ctx);
        CGContextMoveToPoint(ctx, 7.4 * s, 11.8 * s);
        CGContextAddLineToPoint(ctx, 10.2 * s, 7.6 * s);
        CGContextAddLineToPoint(ctx, 15.6 * s, 7.6 * s);
        CGContextAddLineToPoint(ctx, 17.2 * s, 11.4 * s);
        if (solid) { CGContextClosePath(ctx); CGContextFillPath(ctx); }
        else CGContextStrokePath(ctx);
        // Water wave below
        if (solid) CGContextSetLineWidth(ctx, 1.9 * s);
        CGContextBeginPath(ctx);
        CGContextMoveToPoint(ctx, 3.0 * s, 19.4 * s);
        CGContextAddQuadCurveToPoint(ctx, 6.0 * s, 17.4 * s, 9.0 * s, 19.4 * s);
        CGContextAddQuadCurveToPoint(ctx, 12.0 * s, 21.4 * s, 15.0 * s, 19.4 * s);
        CGContextAddQuadCurveToPoint(ctx, 18.0 * s, 17.4 * s, 21.0 * s, 19.4 * s);
        CGContextStrokePath(ctx);
        break;
    }
    case 49: { // SIREN (Emergency & Military — flashing beacon dome + rays)
        CGContextBeginPath(ctx);
        CGContextMoveToPoint(ctx, 6.8 * s, 17.2 * s);
        CGContextAddLineToPoint(ctx, 7.8 * s, 11.2 * s);
        CGContextAddArc(ctx, 12.0 * s, 11.2 * s, 4.2 * s, M_PI, 0.0, 0);
        CGContextAddLineToPoint(ctx, 17.2 * s, 17.2 * s);
        CGContextClosePath(ctx);
        if (solid) CGContextFillPath(ctx);
        else CGContextStrokePath(ctx);
        // Base bar + flash rays
        if (solid) CGContextSetLineWidth(ctx, 2.0 * s);
        CGContextBeginPath(ctx);
        CGContextMoveToPoint(ctx, 4.4 * s, 19.8 * s);  CGContextAddLineToPoint(ctx, 19.6 * s, 19.8 * s);
        CGContextMoveToPoint(ctx, 12.0 * s, 2.6 * s);  CGContextAddLineToPoint(ctx, 12.0 * s, 5.2 * s);
        CGContextMoveToPoint(ctx, 5.4 * s, 5.4 * s);   CGContextAddLineToPoint(ctx, 7.4 * s, 7.4 * s);
        CGContextMoveToPoint(ctx, 18.6 * s, 5.4 * s);  CGContextAddLineToPoint(ctx, 16.6 * s, 7.4 * s);
        CGContextMoveToPoint(ctx, 2.8 * s, 11.4 * s);  CGContextAddLineToPoint(ctx, 5.2 * s, 11.4 * s);
        CGContextMoveToPoint(ctx, 21.2 * s, 11.4 * s); CGContextAddLineToPoint(ctx, 18.8 * s, 11.4 * s);
        CGContextStrokePath(ctx);
        break;
    }
    case 50: { // TRUCK (Vans, Trucks & Utility — box cargo truck)
        if (solid) {
            CGContextFillRect(ctx, CGRectMake(2.6 * s, 6.2 * s, 12.4 * s, 9.6 * s));
            CGContextBeginPath(ctx);
            CGContextMoveToPoint(ctx, 15.6 * s, 9.2 * s);
            CGContextAddLineToPoint(ctx, 19.2 * s, 9.2 * s);
            CGContextAddLineToPoint(ctx, 21.4 * s, 12.2 * s);
            CGContextAddLineToPoint(ctx, 21.4 * s, 15.8 * s);
            CGContextAddLineToPoint(ctx, 15.6 * s, 15.8 * s);
            CGContextClosePath(ctx);
            CGContextFillPath(ctx);
            CGContextSetGrayFillColor(ctx, 0.0, 1.0);
            CGContextFillRect(ctx, CGRectMake(16.8 * s, 10.4 * s, 2.6 * s, 2.2 * s));
            CGContextFillEllipseInRect(ctx, CGRectMake(4.4 * s, 13.4 * s, 4.8 * s, 4.8 * s));
            CGContextFillEllipseInRect(ctx, CGRectMake(15.6 * s, 13.4 * s, 4.8 * s, 4.8 * s));
            CGContextSetGrayFillColor(ctx, 1.0, 1.0);
            CGContextFillEllipseInRect(ctx, CGRectMake(5.2 * s, 14.2 * s, 3.2 * s, 3.2 * s));
            CGContextFillEllipseInRect(ctx, CGRectMake(16.4 * s, 14.2 * s, 3.2 * s, 3.2 * s));
        } else {
            CGContextStrokeRect(ctx, CGRectMake(2.8 * s, 6.4 * s, 12.2 * s, 9.4 * s));
            CGContextBeginPath(ctx);
            CGContextMoveToPoint(ctx, 15.0 * s, 9.4 * s);
            CGContextAddLineToPoint(ctx, 19.0 * s, 9.4 * s);
            CGContextAddLineToPoint(ctx, 21.2 * s, 12.2 * s);
            CGContextAddLineToPoint(ctx, 21.2 * s, 15.8 * s);
            CGContextAddLineToPoint(ctx, 15.0 * s, 15.8 * s);
            CGContextStrokePath(ctx);
            CGContextSetGrayFillColor(ctx, 0.0, 1.0);
            CGContextFillEllipseInRect(ctx, CGRectMake(4.8 * s, 13.8 * s, 3.8 * s, 3.8 * s));
            CGContextFillEllipseInRect(ctx, CGRectMake(15.8 * s, 13.8 * s, 3.8 * s, 3.8 * s));
            CGContextSetGrayFillColor(ctx, 1.0, 1.0);
            CGContextStrokeEllipseInRect(ctx, CGRectMake(4.8 * s, 13.8 * s, 3.8 * s, 3.8 * s));
            CGContextStrokeEllipseInRect(ctx, CGRectMake(15.8 * s, 13.8 * s, 3.8 * s, 3.8 * s));
        }
        break;
    }
    case 51: { // SUN (Time preset — radiant sun)
        CGRect core = CGRectMake(7.6 * s, 7.6 * s, 8.8 * s, 8.8 * s);
        if (solid) CGContextFillEllipseInRect(ctx, core);
        else CGContextStrokeEllipseInRect(ctx, core);
        if (solid) CGContextSetLineWidth(ctx, 2.05 * s);
        for (int i = 0; i < 8; i++) {
            double ang = i * (M_PI / 4.0);
            CGFloat dx = (CGFloat)std::cos(ang), dy = (CGFloat)std::sin(ang);
            CGContextBeginPath(ctx);
            CGContextMoveToPoint(ctx, (12.0f + dx * 6.8f) * s, (12.0f + dy * 6.8f) * s);
            CGContextAddLineToPoint(ctx, (12.0f + dx * 9.5f) * s, (12.0f + dy * 9.5f) * s);
            CGContextStrokePath(ctx);
        }
        break;
    }
    case 52: { // FAST_FWD (Time-lapse skies — double forward triangles)
        for (int t = 0; t < 2; t++) {
            CGFloat ox = (t == 0 ? 3.2f : 12.2f);
            CGContextBeginPath(ctx);
            CGContextMoveToPoint(ctx, ox * s, 6.2 * s);
            CGContextAddLineToPoint(ctx, (ox + 8.4f) * s, 12.0 * s);
            CGContextAddLineToPoint(ctx, ox * s, 17.8 * s);
            CGContextClosePath(ctx);
            if (solid) CGContextFillPath(ctx);
            else CGContextStrokePath(ctx);
        }
        break;
    }
    case 53: { // DASH (Speedometer HUD — minimal rounded HUD pill with dial)
        CGPathRef p = CGPathCreateWithRoundedRect(CGRectMake(2.6 * s, 6.2 * s, 18.8 * s, 11.6 * s), 3.6 * s, 3.6 * s, nullptr);
        CGContextAddPath(ctx, p);
        if (solid) {
            CGContextFillPath(ctx);
            CGContextSetGrayStrokeColor(ctx, 0.0, 1.0);
            CGContextSetLineWidth(ctx, 1.8 * s);
        } else {
            CGContextStrokePath(ctx);
        }
        CGPathRelease(p);
        // Mini arc & bar inside HUD
        CGContextBeginPath(ctx);
        CGContextAddArc(ctx, 8.6 * s, 13.6 * s, 3.2 * s, 0.95 * M_PI, 2.05 * M_PI, 0);
        CGContextMoveToPoint(ctx, 8.6 * s, 13.6 * s);  CGContextAddLineToPoint(ctx, 10.6 * s, 11.2 * s);
        CGContextMoveToPoint(ctx, 14.0 * s, 10.4 * s); CGContextAddLineToPoint(ctx, 18.4 * s, 10.4 * s);
        CGContextMoveToPoint(ctx, 14.0 * s, 13.8 * s); CGContextAddLineToPoint(ctx, 17.2 * s, 13.8 * s);
        CGContextStrokePath(ctx);
        break;
    }
    case 54: { // NITRO (Horn boost [L3] — twin boost chevrons + thrust lines)
        if (solid) CGContextSetLineWidth(ctx, 2.25 * s);
        CGContextBeginPath(ctx);
        CGContextMoveToPoint(ctx, 13.0 * s, 5.4 * s); CGContextAddLineToPoint(ctx, 19.6 * s, 12.0 * s); CGContextAddLineToPoint(ctx, 13.0 * s, 18.6 * s);
        CGContextMoveToPoint(ctx, 7.6 * s, 6.8 * s);  CGContextAddLineToPoint(ctx, 12.8 * s, 12.0 * s); CGContextAddLineToPoint(ctx, 7.6 * s, 17.2 * s);
        CGContextMoveToPoint(ctx, 2.8 * s, 9.2 * s);  CGContextAddLineToPoint(ctx, 6.2 * s, 9.2 * s);
        CGContextMoveToPoint(ctx, 2.4 * s, 14.8 * s); CGContextAddLineToPoint(ctx, 6.2 * s, 14.8 * s);
        CGContextStrokePath(ctx);
        break;
    }
    case 55: { // BOOKMARK (Saved locations — crisp bookmark ribbon)
        CGContextBeginPath(ctx);
        CGContextMoveToPoint(ctx, 6.2 * s, 3.6 * s);
        CGContextAddLineToPoint(ctx, 17.8 * s, 3.6 * s);
        CGContextAddLineToPoint(ctx, 17.8 * s, 20.4 * s);
        CGContextAddLineToPoint(ctx, 12.0 * s, 16.0 * s);
        CGContextAddLineToPoint(ctx, 6.2 * s, 20.4 * s);
        CGContextClosePath(ctx);
        if (solid) CGContextFillPath(ctx);
        else CGContextStrokePath(ctx);
        break;
    }
    case 56: { // CASH (Add $250,000 — crisp rounded banknote with center emblem)
        CGPathRef bill = CGPathCreateWithRoundedRect(CGRectMake(2.6 * s, 5.8 * s, 18.8 * s, 12.4 * s), 2.2 * s, 2.2 * s, nullptr);
        CGContextAddPath(ctx, bill);
        if (solid) {
            CGContextFillPath(ctx);
            CGContextSetGrayStrokeColor(ctx, 0.0, 1.0);
            CGContextSetGrayFillColor(ctx, 0.0, 1.0);
            CGContextSetLineWidth(ctx, 1.7 * s);
            // Cutout inner S-mark + vertical bar
            CGContextBeginPath(ctx);
            CGContextMoveToPoint(ctx, 12.0 * s, 7.6 * s); CGContextAddLineToPoint(ctx, 12.0 * s, 16.4 * s);
            CGContextStrokePath(ctx);
            CGContextBeginPath(ctx);
            CGContextMoveToPoint(ctx, 14.2 * s, 9.6 * s);
            CGContextAddCurveToPoint(ctx, 14.2 * s, 8.3 * s, 9.8 * s, 8.3 * s, 9.8 * s, 10.2 * s);
            CGContextAddCurveToPoint(ctx, 9.8 * s, 12.0 * s, 14.2 * s, 12.0 * s, 14.2 * s, 13.8 * s);
            CGContextAddCurveToPoint(ctx, 14.2 * s, 15.7 * s, 9.8 * s, 15.7 * s, 9.8 * s, 14.4 * s);
            CGContextStrokePath(ctx);
            // Tiny corner accent dots
            CGContextFillEllipseInRect(ctx, CGRectMake(4.8 * s, 10.9 * s, 2.2 * s, 2.2 * s));
            CGContextFillEllipseInRect(ctx, CGRectMake(17.0 * s, 10.9 * s, 2.2 * s, 2.2 * s));
        } else {
            CGContextStrokePath(ctx);
            CGContextSetLineWidth(ctx, 1.5 * s);
            CGContextBeginPath(ctx);
            CGContextMoveToPoint(ctx, 12.0 * s, 7.8 * s); CGContextAddLineToPoint(ctx, 12.0 * s, 16.2 * s);
            CGContextStrokePath(ctx);
            CGContextBeginPath(ctx);
            CGContextMoveToPoint(ctx, 14.0 * s, 9.8 * s);
            CGContextAddCurveToPoint(ctx, 14.0 * s, 8.5 * s, 10.0 * s, 8.5 * s, 10.0 * s, 10.2 * s);
            CGContextAddCurveToPoint(ctx, 10.0 * s, 12.0 * s, 14.0 * s, 12.0 * s, 14.0 * s, 13.8 * s);
            CGContextAddCurveToPoint(ctx, 14.0 * s, 15.5 * s, 10.0 * s, 15.5 * s, 10.0 * s, 14.2 * s);
            CGContextStrokePath(ctx);
            CGContextFillEllipseInRect(ctx, CGRectMake(5.0 * s, 11.1 * s, 1.8 * s, 1.8 * s));
            CGContextFillEllipseInRect(ctx, CGRectMake(17.2 * s, 11.1 * s, 1.8 * s, 1.8 * s));
        }
        CGPathRelease(bill);
        break;
    }
    case 57: { // CASH_OFF (Reset cash — slashed banknote)
        CGPathRef bill = CGPathCreateWithRoundedRect(CGRectMake(2.6 * s, 5.8 * s, 18.8 * s, 12.4 * s), 2.2 * s, 2.2 * s, nullptr);
        CGContextAddPath(ctx, bill);
        if (solid) {
            CGContextFillPath(ctx);
            CGContextSetGrayFillColor(ctx, 0.0, 1.0);
            CGContextFillEllipseInRect(ctx, CGRectMake(9.2 * s, 9.2 * s, 5.6 * s, 5.6 * s));
            CGContextSetGrayFillColor(ctx, 1.0, 1.0);
            CGContextFillEllipseInRect(ctx, CGRectMake(10.6 * s, 10.6 * s, 2.8 * s, 2.8 * s));
        } else {
            CGContextStrokePath(ctx);
            CGContextStrokeEllipseInRect(ctx, CGRectMake(9.4 * s, 9.4 * s, 5.2 * s, 5.2 * s));
        }
        CGPathRelease(bill);
        CGContextSetGrayStrokeColor(ctx, 0.0, 1.0);
        CGContextSetLineWidth(ctx, 3.8 * s);
        CGContextBeginPath(ctx);
        CGContextMoveToPoint(ctx, 3.8 * s, 3.8 * s); CGContextAddLineToPoint(ctx, 20.2 * s, 20.2 * s);
        CGContextStrokePath(ctx);
        CGContextSetGrayStrokeColor(ctx, 1.0, 1.0);
        CGContextSetLineWidth(ctx, (solid ? 2.15 : 1.75) * s);
        CGContextBeginPath(ctx);
        CGContextMoveToPoint(ctx, 4.0 * s, 4.0 * s); CGContextAddLineToPoint(ctx, 20.0 * s, 20.0 * s);
        CGContextStrokePath(ctx);
        break;
    }
    case 58: { // AMMO (Refill all ammo — twin upright cartridges)
        CGFloat cx[2] = { 8.4f, 15.6f };
        for (int i = 0; i < 2; i++) {
            CGFloat x = cx[i];
            CGContextBeginPath(ctx);
            CGContextMoveToPoint(ctx, (x - 2.3f) * s, 19.8 * s);
            CGContextAddLineToPoint(ctx, (x - 2.3f) * s, 10.4 * s);
            CGContextAddQuadCurveToPoint(ctx, (x - 2.3f) * s, 5.6 * s, x * s, 3.4 * s);
            CGContextAddQuadCurveToPoint(ctx, (x + 2.3f) * s, 5.6 * s, (x + 2.3f) * s, 10.4 * s);
            CGContextAddLineToPoint(ctx, (x + 2.3f) * s, 19.8 * s);
            CGContextClosePath(ctx);
            if (solid) {
                CGContextFillPath(ctx);
                CGContextSetGrayStrokeColor(ctx, 0.0, 1.0);
                CGContextSetLineWidth(ctx, 1.3 * s);
                CGContextBeginPath(ctx);
                CGContextMoveToPoint(ctx, (x - 2.4f) * s, 16.8 * s);
                CGContextAddLineToPoint(ctx, (x + 2.4f) * s, 16.8 * s);
                CGContextStrokePath(ctx);
                CGContextSetGrayStrokeColor(ctx, 1.0, 1.0);
            } else {
                CGContextStrokePath(ctx);
                CGContextSetLineWidth(ctx, 1.4 * s);
                CGContextBeginPath(ctx);
                CGContextMoveToPoint(ctx, (x - 2.2f) * s, 16.8 * s);
                CGContextAddLineToPoint(ctx, (x + 2.2f) * s, 16.8 * s);
                CGContextStrokePath(ctx);
                CGContextSetLineWidth(ctx, 1.65 * s);
            }
        }
        break;
    }
    case 59: { // INFINITY (Infinite ammo — clean continuous infinity loop)
        CGContextSetLineWidth(ctx, (solid ? 2.4 : 1.85) * s);
        CGContextBeginPath(ctx);
        CGContextMoveToPoint(ctx, 12.0 * s, 12.0 * s);
        CGContextAddCurveToPoint(ctx, 9.2 * s, 6.2 * s, 3.0 * s, 6.6 * s, 3.0 * s, 12.0 * s);
        CGContextAddCurveToPoint(ctx, 3.0 * s, 17.4 * s, 9.2 * s, 17.8 * s, 12.0 * s, 12.0 * s);
        CGContextAddCurveToPoint(ctx, 14.8 * s, 6.2 * s, 21.0 * s, 6.6 * s, 21.0 * s, 12.0 * s);
        CGContextAddCurveToPoint(ctx, 21.0 * s, 17.4 * s, 14.8 * s, 17.8 * s, 12.0 * s, 12.0 * s);
        CGContextClosePath(ctx);
        CGContextStrokePath(ctx);
        break;
    }
    case 60: { // NOCLIP (Sleek gliding paper-plane / free-fly chevron)
        CGContextBeginPath(ctx);
        CGContextMoveToPoint(ctx, 20.6 * s, 4.0 * s);
        CGContextAddLineToPoint(ctx, 3.6 * s, 10.6 * s);
        CGContextAddLineToPoint(ctx, 10.6 * s, 13.2 * s);
        CGContextAddLineToPoint(ctx, 13.4 * s, 20.4 * s);
        CGContextClosePath(ctx);
        if (solid) {
            CGContextFillPath(ctx);
            CGContextSetGrayStrokeColor(ctx, 0.0, 1.0);
            CGContextSetLineWidth(ctx, 1.5 * s);
            CGContextBeginPath(ctx);
            CGContextMoveToPoint(ctx, 10.6 * s, 13.2 * s);
            CGContextAddLineToPoint(ctx, 19.6 * s, 4.8 * s);
            CGContextStrokePath(ctx);
            CGContextSetGrayStrokeColor(ctx, 1.0, 1.0);
        } else {
            CGContextStrokePath(ctx);
            CGContextSetLineWidth(ctx, 1.45 * s);
            CGContextBeginPath(ctx);
            CGContextMoveToPoint(ctx, 10.6 * s, 13.2 * s);
            CGContextAddLineToPoint(ctx, 20.0 * s, 4.4 * s);
            CGContextStrokePath(ctx);
        }
        break;
    }
    case 61: { // STAMINA (Energy pulse inside athletic stamina circle)
        if (solid) {
            CGContextFillEllipseInRect(ctx, CGRectMake(3.0 * s, 3.0 * s, 18.0 * s, 18.0 * s));
            CGContextSetGrayStrokeColor(ctx, 0.0, 1.0);
            CGContextSetLineWidth(ctx, 2.0 * s);
            CGContextBeginPath(ctx);
            CGContextMoveToPoint(ctx, 5.2 * s, 12.4 * s);
            CGContextAddLineToPoint(ctx, 8.2 * s, 12.4 * s);
            CGContextAddLineToPoint(ctx, 10.2 * s, 7.6 * s);
            CGContextAddLineToPoint(ctx, 13.2 * s, 16.4 * s);
            CGContextAddLineToPoint(ctx, 15.4 * s, 12.4 * s);
            CGContextAddLineToPoint(ctx, 18.8 * s, 12.4 * s);
            CGContextStrokePath(ctx);
            CGContextSetGrayStrokeColor(ctx, 1.0, 1.0);
        } else {
            CGContextStrokeEllipseInRect(ctx, CGRectMake(3.2 * s, 3.2 * s, 17.6 * s, 17.6 * s));
            CGContextSetLineWidth(ctx, 1.7 * s);
            CGContextBeginPath(ctx);
            CGContextMoveToPoint(ctx, 5.8 * s, 12.4 * s);
            CGContextAddLineToPoint(ctx, 8.4 * s, 12.4 * s);
            CGContextAddLineToPoint(ctx, 10.2 * s, 8.0 * s);
            CGContextAddLineToPoint(ctx, 13.2 * s, 16.0 * s);
            CGContextAddLineToPoint(ctx, 15.4 * s, 12.4 * s);
            CGContextAddLineToPoint(ctx, 18.2 * s, 12.4 * s);
            CGContextStrokePath(ctx);
        }
        break;
    }
    case 62: { // TROPHY (Max character stats)
        // Cup body
        CGContextBeginPath(ctx);
        CGContextMoveToPoint(ctx, 7.2 * s, 4.2 * s);
        CGContextAddLineToPoint(ctx, 16.8 * s, 4.2 * s);
        CGContextAddLineToPoint(ctx, 16.2 * s, 10.8 * s);
        CGContextAddQuadCurveToPoint(ctx, 15.6 * s, 15.0 * s, 12.0 * s, 15.2 * s);
        CGContextAddQuadCurveToPoint(ctx, 8.4 * s, 15.0 * s, 7.8 * s, 10.8 * s);
        CGContextClosePath(ctx);
        if (solid) CGContextFillPath(ctx); else CGContextStrokePath(ctx);
        // Handles
        CGContextSetLineWidth(ctx, (solid ? 1.8 : 1.55) * s);
        CGContextBeginPath(ctx);
        CGContextMoveToPoint(ctx, 7.3 * s, 6.2 * s);
        CGContextAddCurveToPoint(ctx, 3.8 * s, 6.2 * s, 3.8 * s, 11.4 * s, 8.0 * s, 11.4 * s);
        CGContextMoveToPoint(ctx, 16.7 * s, 6.2 * s);
        CGContextAddCurveToPoint(ctx, 20.2 * s, 6.2 * s, 20.2 * s, 11.4 * s, 16.0 * s, 11.4 * s);
        // Stem + pedestal
        CGContextMoveToPoint(ctx, 12.0 * s, 15.2 * s);
        CGContextAddLineToPoint(ctx, 12.0 * s, 19.2 * s);
        CGContextMoveToPoint(ctx, 8.0 * s, 19.6 * s);
        CGContextAddLineToPoint(ctx, 16.0 * s, 19.6 * s);
        CGContextStrokePath(ctx);
        break;
    }
    case 63: { // MOON (Moon gravity — crisp crescent + accent star)
        CGContextBeginPath(ctx);
        CGContextMoveToPoint(ctx, 15.6 * s, 4.2 * s);
        CGContextAddCurveToPoint(ctx, 8.8 * s, 3.8 * s, 3.8 * s, 8.8 * s, 4.4 * s, 14.8 * s);
        CGContextAddCurveToPoint(ctx, 5.0 * s, 19.6 * s, 10.6 * s, 21.8 * s, 16.6 * s, 18.8 * s);
        CGContextAddCurveToPoint(ctx, 11.2 * s, 18.6 * s, 9.0 * s, 14.0 * s, 10.8 * s, 9.4 * s);
        CGContextAddCurveToPoint(ctx, 11.8 * s, 6.8 * s, 13.6 * s, 5.2 * s, 15.6 * s, 4.2 * s);
        CGContextClosePath(ctx);
        if (solid) CGContextFillPath(ctx); else CGContextStrokePath(ctx);
        // Tiny star dot at upper-right
        CGContextFillEllipseInRect(ctx, CGRectMake(16.6 * s, 7.0 * s, 2.8 * s, 2.8 * s));
        break;
    }
    case 64: { // SHOCKWAVE (Central blast dot + concentric expanding rings)
        CGContextFillEllipseInRect(ctx, CGRectMake(9.6 * s, 9.6 * s, 4.8 * s, 4.8 * s));
        CGContextSetLineWidth(ctx, (solid ? 1.9 : 1.55) * s);
        CGContextStrokeEllipseInRect(ctx, CGRectMake(6.4 * s, 6.4 * s, 11.2 * s, 11.2 * s));
        CGContextBeginPath(ctx);
        CGContextAddArc(ctx, 12.0 * s, 12.0 * s, 8.8 * s, -0.55, 0.55, 0);
        CGContextStrokePath(ctx);
        CGContextBeginPath(ctx);
        CGContextAddArc(ctx, 12.0 * s, 12.0 * s, 8.8 * s, M_PI - 0.55, M_PI + 0.55, 0);
        CGContextStrokePath(ctx);
        CGContextBeginPath(ctx);
        CGContextAddArc(ctx, 12.0 * s, 12.0 * s, 8.8 * s, M_PI * 0.5 - 0.55, M_PI * 0.5 + 0.55, 0);
        CGContextStrokePath(ctx);
        CGContextBeginPath(ctx);
        CGContextAddArc(ctx, 12.0 * s, 12.0 * s, 8.8 * s, -M_PI * 0.5 - 0.55, -M_PI * 0.5 + 0.55, 0);
        CGContextStrokePath(ctx);
        break;
    }
    case 65: { // SEASON (Botanical leaf with stem)
        CGContextBeginPath(ctx);
        CGContextMoveToPoint(ctx, 5.2 * s, 18.8 * s);
        CGContextAddCurveToPoint(ctx, 4.6 * s, 9.8 * s, 10.0 * s, 4.4 * s, 19.4 * s, 4.6 * s);
        CGContextAddCurveToPoint(ctx, 19.6 * s, 14.0 * s, 14.2 * s, 19.4 * s, 5.2 * s, 18.8 * s);
        CGContextClosePath(ctx);
        if (solid) {
            CGContextFillPath(ctx);
            CGContextSetGrayStrokeColor(ctx, 0.0, 1.0);
            CGContextSetLineWidth(ctx, 1.6 * s);
            CGContextBeginPath(ctx);
            CGContextMoveToPoint(ctx, 6.0 * s, 18.0 * s);
            CGContextAddLineToPoint(ctx, 15.8 * s, 8.2 * s);
            CGContextStrokePath(ctx);
            CGContextSetGrayStrokeColor(ctx, 1.0, 1.0);
            CGContextSetLineWidth(ctx, 1.9 * s);
            CGContextBeginPath(ctx);
            CGContextMoveToPoint(ctx, 4.0 * s, 20.0 * s);
            CGContextAddLineToPoint(ctx, 6.6 * s, 17.4 * s);
            CGContextStrokePath(ctx);
        } else {
            CGContextStrokePath(ctx);
            CGContextSetLineWidth(ctx, 1.55 * s);
            CGContextBeginPath(ctx);
            CGContextMoveToPoint(ctx, 4.0 * s, 20.0 * s);
            CGContextAddLineToPoint(ctx, 15.6 * s, 8.4 * s);
            CGContextStrokePath(ctx);
        }
        break;
    }
    case 66: { // EYE (Visual clean-up — crisp open eye)
        CGContextBeginPath(ctx);
        CGContextMoveToPoint(ctx, 2.6 * s, 12.0 * s);
        CGContextAddQuadCurveToPoint(ctx, 12.0 * s, 4.6 * s, 21.4 * s, 12.0 * s);
        CGContextAddQuadCurveToPoint(ctx, 12.0 * s, 19.4 * s, 2.6 * s, 12.0 * s);
        CGContextClosePath(ctx);
        if (solid) {
            CGContextFillPath(ctx);
            CGContextSetGrayFillColor(ctx, 0.0, 1.0);
            CGContextFillEllipseInRect(ctx, CGRectMake(8.6 * s, 8.6 * s, 6.8 * s, 6.8 * s));
            CGContextSetGrayFillColor(ctx, 1.0, 1.0);
            CGContextFillEllipseInRect(ctx, CGRectMake(10.4 * s, 10.4 * s, 3.2 * s, 3.2 * s));
        } else {
            CGContextStrokePath(ctx);
            CGContextStrokeEllipseInRect(ctx, CGRectMake(9.0 * s, 9.0 * s, 6.0 * s, 6.0 * s));
            CGContextFillEllipseInRect(ctx, CGRectMake(10.8 * s, 10.8 * s, 2.4 * s, 2.4 * s));
        }
        break;
    }
    case 67: { // SAVE (Auto-restore — rounded save diskette)
        CGPathRef body = CGPathCreateWithRoundedRect(CGRectMake(4.0 * s, 4.0 * s, 16.0 * s, 16.0 * s), 2.2 * s, 2.2 * s, nullptr);
        CGContextAddPath(ctx, body);
        if (solid) {
            CGContextFillPath(ctx);
            CGContextSetGrayFillColor(ctx, 0.0, 1.0);
            CGContextFillRect(ctx, CGRectMake(7.6 * s, 4.2 * s, 7.6 * s, 5.2 * s));
            CGContextFillRect(ctx, CGRectMake(7.2 * s, 13.0 * s, 9.6 * s, 6.4 * s));
            CGContextSetGrayFillColor(ctx, 1.0, 1.0);
            CGContextFillRect(ctx, CGRectMake(12.2 * s, 5.2 * s, 1.8 * s, 3.2 * s));
        } else {
            CGContextStrokePath(ctx);
            CGContextSetLineWidth(ctx, 1.45 * s);
            CGContextStrokeRect(ctx, CGRectMake(7.8 * s, 4.2 * s, 7.6 * s, 5.0 * s));
            CGContextStrokeRect(ctx, CGRectMake(7.2 * s, 13.2 * s, 9.6 * s, 6.4 * s));
        }
        CGPathRelease(body);
        break;
    }
    case 68: { // HOME (Safehouse)
        if (solid) {
            CGContextBeginPath(ctx);
            CGContextMoveToPoint(ctx, 3.0 * s, 11.4 * s);
            CGContextAddLineToPoint(ctx, 12.0 * s, 3.6 * s);
            CGContextAddLineToPoint(ctx, 21.0 * s, 11.4 * s);
            CGContextAddLineToPoint(ctx, 18.6 * s, 11.4 * s);
            CGContextAddLineToPoint(ctx, 18.6 * s, 20.4 * s);
            CGContextAddLineToPoint(ctx, 5.4 * s, 20.4 * s);
            CGContextAddLineToPoint(ctx, 5.4 * s, 11.4 * s);
            CGContextClosePath(ctx);
            CGContextFillPath(ctx);
            CGContextSetGrayFillColor(ctx, 0.0, 1.0);
            CGContextFillRect(ctx, CGRectMake(9.8 * s, 14.0 * s, 4.4 * s, 6.4 * s));
        } else {
            CGContextBeginPath(ctx);
            CGContextMoveToPoint(ctx, 3.2 * s, 11.2 * s);
            CGContextAddLineToPoint(ctx, 12.0 * s, 3.8 * s);
            CGContextAddLineToPoint(ctx, 20.8 * s, 11.2 * s);
            CGContextStrokePath(ctx);
            CGContextBeginPath(ctx);
            CGContextMoveToPoint(ctx, 5.8 * s, 9.6 * s);
            CGContextAddLineToPoint(ctx, 5.8 * s, 20.0 * s);
            CGContextAddLineToPoint(ctx, 18.2 * s, 20.0 * s);
            CGContextAddLineToPoint(ctx, 18.2 * s, 9.6 * s);
            CGContextStrokePath(ctx);
            CGContextSetLineWidth(ctx, 1.45 * s);
            CGContextStrokeRect(ctx, CGRectMake(10.0 * s, 14.4 * s, 4.0 * s, 5.6 * s));
        }
        break;
    }
    case 69: { // BAG (Store / Pawn & Loan)
        CGContextBeginPath(ctx);
        CGContextMoveToPoint(ctx, 5.0 * s, 9.4 * s);
        CGContextAddLineToPoint(ctx, 19.0 * s, 9.4 * s);
        CGContextAddLineToPoint(ctx, 17.9 * s, 19.8 * s);
        CGContextAddLineToPoint(ctx, 6.1 * s, 19.8 * s);
        CGContextClosePath(ctx);
        if (solid) CGContextFillPath(ctx);
        else CGContextStrokePath(ctx);
        CGContextBeginPath(ctx);
        CGContextAddArc(ctx, 12.0 * s, 9.4 * s, 3.6 * s, M_PI, 0.0, 0);
        CGContextStrokePath(ctx);
        break;
    }
    case 70: { // SHIRT (Clothing)
        CGContextBeginPath(ctx);
        CGContextMoveToPoint(ctx, 8.4 * s, 4.4 * s);
        CGContextAddQuadCurveToPoint(ctx, 12.0 * s, 7.6 * s, 15.6 * s, 4.4 * s);
        CGContextAddLineToPoint(ctx, 20.4 * s, 7.6 * s);
        CGContextAddLineToPoint(ctx, 18.2 * s, 11.2 * s);
        CGContextAddLineToPoint(ctx, 16.0 * s, 10.0 * s);
        CGContextAddLineToPoint(ctx, 16.0 * s, 20.0 * s);
        CGContextAddLineToPoint(ctx, 8.0 * s, 20.0 * s);
        CGContextAddLineToPoint(ctx, 8.0 * s, 10.0 * s);
        CGContextAddLineToPoint(ctx, 5.8 * s, 11.2 * s);
        CGContextAddLineToPoint(ctx, 3.6 * s, 7.6 * s);
        CGContextClosePath(ctx);
        if (solid) CGContextFillPath(ctx);
        else CGContextStrokePath(ctx);
        break;
    }
    case 71: { // GAS (Gas Station)
        CGPathRef pump = CGPathCreateWithRoundedRect(CGRectMake(4.4 * s, 4.2 * s, 9.6 * s, 15.6 * s), 1.8 * s, 1.8 * s, nullptr);
        CGContextAddPath(ctx, pump);
        if (solid) {
            CGContextFillPath(ctx);
            CGContextSetGrayFillColor(ctx, 0.0, 1.0);
            CGContextFillRect(ctx, CGRectMake(6.4 * s, 6.4 * s, 5.6 * s, 4.4 * s));
        } else {
            CGContextStrokePath(ctx);
            CGContextSetLineWidth(ctx, 1.4 * s);
            CGContextStrokeRect(ctx, CGRectMake(6.6 * s, 6.4 * s, 5.2 * s, 4.2 * s));
        }
        CGPathRelease(pump);
        CGContextSetLineWidth(ctx, 1.65 * s);
        CGContextBeginPath(ctx);
        CGContextMoveToPoint(ctx, 3.4 * s, 20.2 * s);
        CGContextAddLineToPoint(ctx, 15.2 * s, 20.2 * s);
        CGContextMoveToPoint(ctx, 14.0 * s, 9.2 * s);
        CGContextAddLineToPoint(ctx, 16.8 * s, 9.2 * s);
        CGContextAddQuadCurveToPoint(ctx, 18.6 * s, 9.2 * s, 18.6 * s, 11.2 * s);
        CGContextAddLineToPoint(ctx, 18.6 * s, 16.4 * s);
        CGContextAddArc(ctx, 19.8 * s, 16.4 * s, 1.2 * s, M_PI, 0.0, 1);
        CGContextAddLineToPoint(ctx, 21.0 * s, 9.4 * s);
        CGContextAddLineToPoint(ctx, 18.4 * s, 6.2 * s);
        CGContextStrokePath(ctx);
        break;
    }
    case 72: { // SCISSORS (Barber)
        if (solid) CGContextSetLineWidth(ctx, 2.0 * s);
        CGContextStrokeEllipseInRect(ctx, CGRectMake(3.6 * s, 4.6 * s, 5.4 * s, 5.4 * s));
        CGContextStrokeEllipseInRect(ctx, CGRectMake(3.6 * s, 14.0 * s, 5.4 * s, 5.4 * s));
        CGContextBeginPath(ctx);
        CGContextMoveToPoint(ctx, 8.6 * s, 8.4 * s);
        CGContextAddLineToPoint(ctx, 20.2 * s, 17.2 * s);
        CGContextMoveToPoint(ctx, 8.6 * s, 15.6 * s);
        CGContextAddLineToPoint(ctx, 20.2 * s, 6.8 * s);
        CGContextStrokePath(ctx);
        break;
    }
    case 73: { // HOSPITAL (Medical cross)
        CGPathRef box = CGPathCreateWithRoundedRect(CGRectMake(3.8 * s, 3.8 * s, 16.4 * s, 16.4 * s), 3.2 * s, 3.2 * s, nullptr);
        CGContextAddPath(ctx, box);
        if (solid) {
            CGContextFillPath(ctx);
            CGContextSetGrayFillColor(ctx, 0.0, 1.0);
            CGContextFillRect(ctx, CGRectMake(10.4 * s, 7.2 * s, 3.2 * s, 9.6 * s));
            CGContextFillRect(ctx, CGRectMake(7.2 * s, 10.4 * s, 9.6 * s, 3.2 * s));
        } else {
            CGContextStrokePath(ctx);
            CGContextSetLineWidth(ctx, 2.0 * s);
            CGContextBeginPath(ctx);
            CGContextMoveToPoint(ctx, 12.0 * s, 7.6 * s); CGContextAddLineToPoint(ctx, 12.0 * s, 16.4 * s);
            CGContextMoveToPoint(ctx, 7.6 * s, 12.0 * s); CGContextAddLineToPoint(ctx, 16.4 * s, 12.0 * s);
            CGContextStrokePath(ctx);
        }
        CGPathRelease(box);
        break;
    }
    case 74: { // MUSIC (Nightclub)
        CGContextBeginPath(ctx);
        CGContextMoveToPoint(ctx, 9.2 * s, 17.4 * s);
        CGContextAddLineToPoint(ctx, 9.2 * s, 6.2 * s);
        CGContextAddLineToPoint(ctx, 19.2 * s, 4.2 * s);
        CGContextAddLineToPoint(ctx, 19.2 * s, 15.4 * s);
        CGContextStrokePath(ctx);
        if (solid) {
            CGContextFillEllipseInRect(ctx, CGRectMake(4.0 * s, 14.8 * s, 5.6 * s, 5.0 * s));
            CGContextFillEllipseInRect(ctx, CGRectMake(14.0 * s, 12.8 * s, 5.6 * s, 5.0 * s));
        } else {
            CGContextStrokeEllipseInRect(ctx, CGRectMake(4.2 * s, 15.0 * s, 5.0 * s, 4.6 * s));
            CGContextStrokeEllipseInRect(ctx, CGRectMake(14.2 * s, 13.0 * s, 5.0 * s, 4.6 * s));
        }
        break;
    }
    case 75: { // FLAG (Street Race)
        CGContextBeginPath(ctx);
        CGContextMoveToPoint(ctx, 5.6 * s, 20.4 * s);
        CGContextAddLineToPoint(ctx, 5.6 * s, 4.0 * s);
        CGContextStrokePath(ctx);
        CGContextBeginPath(ctx);
        CGContextMoveToPoint(ctx, 5.8 * s, 4.6 * s);
        CGContextAddLineToPoint(ctx, 19.2 * s, 4.6 * s);
        CGContextAddLineToPoint(ctx, 16.0 * s, 9.2 * s);
        CGContextAddLineToPoint(ctx, 19.2 * s, 13.8 * s);
        CGContextAddLineToPoint(ctx, 5.8 * s, 13.8 * s);
        CGContextClosePath(ctx);
        if (solid) CGContextFillPath(ctx);
        else CGContextStrokePath(ctx);
        break;
    }
    default: break;
    }
}

// Solid PlayStation prompt circle with dark cutout inner symbol (0=Cross, 1=Circle, 2=Square, 3=L3, 4=R3, 5=Triangle)
static void DrawPsButton(CGContextRef ctx, int which, int sz) {
    CGFloat s = sz / 20.0;
    CGContextSetGrayFillColor(ctx, 1.0, 1.0);
    CGContextFillEllipseInRect(ctx, CGRectMake(0.8 * s, 0.8 * s, 18.4 * s, 18.4 * s));
    CGContextSetGrayStrokeColor(ctx, 0.0, 1.0);
    CGContextSetLineWidth(ctx, 2.0 * s);
    CGContextSetLineCap(ctx, kCGLineCapSquare);
    CGContextSetLineJoin(ctx, kCGLineJoinMiter);
    if (which == 0) { // Cross
        CGContextBeginPath(ctx);
        CGContextMoveToPoint(ctx, 6.2 * s, 6.2 * s); CGContextAddLineToPoint(ctx, 13.8 * s, 13.8 * s);
        CGContextMoveToPoint(ctx, 13.8 * s, 6.2 * s); CGContextAddLineToPoint(ctx, 6.2 * s, 13.8 * s);
        CGContextStrokePath(ctx);
    } else if (which == 1) { // Circle
        CGContextStrokeEllipseInRect(ctx, CGRectMake(5.6 * s, 5.6 * s, 8.8 * s, 8.8 * s));
    } else if (which == 2) { // Square
        CGContextStrokeRect(ctx, CGRectMake(6.1 * s, 6.1 * s, 7.8 * s, 7.8 * s));
    } else if (which == 5) { // Triangle
        CGContextSetLineWidth(ctx, 1.85 * s);
        CGContextSetLineJoin(ctx, kCGLineJoinMiter);
        CGContextBeginPath(ctx);
        CGContextMoveToPoint(ctx, 10.0 * s, 5.2 * s);
        CGContextAddLineToPoint(ctx, 14.5 * s, 13.2 * s);
        CGContextAddLineToPoint(ctx, 5.5 * s, 13.2 * s);
        CGContextClosePath(ctx);
        CGContextStrokePath(ctx);
    } else if (which == 3) { // L3 stick click
        CGContextSetLineWidth(ctx, 1.75 * s);
        CGContextSetLineCap(ctx, kCGLineCapRound);
        CGContextSetLineJoin(ctx, kCGLineJoinRound);
        // L
        CGContextBeginPath(ctx);
        CGContextMoveToPoint(ctx, 5.3 * s, 6.2 * s);
        CGContextAddLineToPoint(ctx, 5.3 * s, 13.8 * s);
        CGContextAddLineToPoint(ctx, 9.0 * s, 13.8 * s);
        CGContextStrokePath(ctx);
        // 3
        CGContextBeginPath(ctx);
        CGContextMoveToPoint(ctx, 11.0 * s, 6.4 * s);
        CGContextAddLineToPoint(ctx, 14.5 * s, 6.4 * s);
        CGContextAddLineToPoint(ctx, 12.2 * s, 9.7 * s);
        CGContextAddLineToPoint(ctx, 13.8 * s, 9.7 * s);
        CGContextAddQuadCurveToPoint(ctx, 15.2 * s, 10.0 * s, 15.0 * s, 11.8 * s);
        CGContextAddQuadCurveToPoint(ctx, 14.8 * s, 13.8 * s, 12.4 * s, 13.8 * s);
        CGContextAddLineToPoint(ctx, 10.8 * s, 13.6 * s);
        CGContextStrokePath(ctx);
    } else { // R3 stick click
        CGContextSetLineWidth(ctx, 1.70 * s);
        CGContextSetLineCap(ctx, kCGLineCapRound);
        CGContextSetLineJoin(ctx, kCGLineJoinRound);
        // R
        CGContextBeginPath(ctx);
        CGContextMoveToPoint(ctx, 5.0 * s, 13.8 * s);
        CGContextAddLineToPoint(ctx, 5.0 * s, 6.3 * s);
        CGContextAddLineToPoint(ctx, 7.6 * s, 6.3 * s);
        CGContextAddQuadCurveToPoint(ctx, 9.5 * s, 6.3 * s, 9.5 * s, 8.2 * s);
        CGContextAddQuadCurveToPoint(ctx, 9.5 * s, 10.1 * s, 7.6 * s, 10.1 * s);
        CGContextAddLineToPoint(ctx, 5.0 * s, 10.1 * s);
        CGContextMoveToPoint(ctx, 7.4 * s, 10.2 * s);
        CGContextAddLineToPoint(ctx, 9.4 * s, 13.8 * s);
        CGContextStrokePath(ctx);
        // 3
        CGContextBeginPath(ctx);
        CGContextMoveToPoint(ctx, 11.3 * s, 6.4 * s);
        CGContextAddLineToPoint(ctx, 14.7 * s, 6.4 * s);
        CGContextAddLineToPoint(ctx, 12.5 * s, 9.7 * s);
        CGContextAddLineToPoint(ctx, 14.0 * s, 9.7 * s);
        CGContextAddQuadCurveToPoint(ctx, 15.4 * s, 10.0 * s, 15.2 * s, 11.8 * s);
        CGContextAddQuadCurveToPoint(ctx, 15.0 * s, 13.8 * s, 12.7 * s, 13.8 * s);
        CGContextAddLineToPoint(ctx, 11.2 * s, 13.6 * s);
        CGContextStrokePath(ctx);
    }
}

// Authentic PlayStation DualSense 4-arm D-Pad with Right arm solid highlighted (38x38)
static void DrawDpadRight(CGContextRef ctx, int sz) {
    CGFloat s = sz / 24.0;
    CGContextSetLineJoin(ctx, kCGLineJoinRound);
    CGContextSetLineCap(ctx, kCGLineCapRound);

    auto drawArm = [&](int dir, bool filled) {
        CGContextSaveGState(ctx);
        CGContextTranslateCTM(ctx, 12.0 * s, 12.0 * s);
        CGContextRotateCTM(ctx, dir * (M_PI * 0.5)); // 0=Right, 1=Down, 2=Left, 3=Up
        // Pointed DualSense directional cap on +X axis
        CGContextBeginPath(ctx);
        CGContextMoveToPoint(ctx, 2.2 * s, 0.0);
        CGContextAddLineToPoint(ctx, 5.0 * s, -2.8 * s);
        CGContextAddLineToPoint(ctx, 9.6 * s, -2.8 * s);
        CGContextAddQuadCurveToPoint(ctx, 10.8 * s, -2.8 * s, 10.8 * s, -1.6 * s);
        CGContextAddLineToPoint(ctx, 10.8 * s, 1.6 * s);
        CGContextAddQuadCurveToPoint(ctx, 10.8 * s, 2.8 * s, 9.6 * s, 2.8 * s);
        CGContextAddLineToPoint(ctx, 5.0 * s, 2.8 * s);
        CGContextClosePath(ctx);
        if (filled) {
            CGContextSetGrayFillColor(ctx, 1.0, 1.0);
            CGContextFillPath(ctx);
        } else {
            CGContextSetGrayStrokeColor(ctx, 0.52, 1.0);
            CGContextSetLineWidth(ctx, 1.25 * s);
            CGContextStrokePath(ctx);
        }
        CGContextRestoreGState(ctx);
    };

    drawArm(1, false); // Down
    drawArm(2, false); // Left
    drawArm(3, false); // Up
    drawArm(0, true);  // Right (solid bright white!)
}

// D-Pad Left/Right prompt pill (72x46)
static void DrawDpadLr(CGContextRef ctx, int w, int h) {
    CGFloat r = h * 0.46;
    CGContextSetGrayFillColor(ctx, 1.0, 1.0);
    CGPathRef p = CGPathCreateWithRoundedRect(CGRectMake(1, 1, w - 2, h - 2), r, r, nullptr);
    CGContextAddPath(ctx, p);
    CGContextFillPath(ctx);
    CGPathRelease(p);

    CGContextSetGrayFillColor(ctx, 0.0, 1.0);
    // Left triangle
    CGContextBeginPath(ctx);
    CGContextMoveToPoint(ctx, w * 0.16, h * 0.50);
    CGContextAddLineToPoint(ctx, w * 0.41, h * 0.27);
    CGContextAddLineToPoint(ctx, w * 0.41, h * 0.73);
    CGContextClosePath(ctx);
    CGContextFillPath(ctx);
    // Right triangle
    CGContextBeginPath(ctx);
    CGContextMoveToPoint(ctx, w * 0.84, h * 0.50);
    CGContextAddLineToPoint(ctx, w * 0.59, h * 0.27);
    CGContextAddLineToPoint(ctx, w * 0.59, h * 0.73);
    CGContextClosePath(ctx);
    CGContextFillPath(ctx);
}

static void DrawChev(CGContextRef ctx, bool right, int w, int h) {
    CGContextSetGrayStrokeColor(ctx, 1.0, 1.0);
    CGContextSetLineWidth(ctx, w * 0.22);
    CGContextSetLineCap(ctx, kCGLineCapRound);
    CGContextSetLineJoin(ctx, kCGLineJoinRound);
    CGContextBeginPath(ctx);
    if (right) {
        CGContextMoveToPoint(ctx, w * 0.25, h * 0.16);
        CGContextAddLineToPoint(ctx, w * 0.78, h * 0.50);
        CGContextAddLineToPoint(ctx, w * 0.25, h * 0.84);
    } else {
        CGContextMoveToPoint(ctx, w * 0.75, h * 0.16);
        CGContextAddLineToPoint(ctx, w * 0.22, h * 0.50);
        CGContextAddLineToPoint(ctx, w * 0.75, h * 0.84);
    }
    CGContextStrokePath(ctx);
}

static void EmitArray(FILE* f, const char* decl, const std::vector<uint8_t>& v) {
    fprintf(f, "%s[%zu] = {\n", decl, v.size());
    for (size_t i = 0; i < v.size(); i++) {
        if (i % 16 == 0) fprintf(f, "    ");
        fprintf(f, "0x%02x%s", v[i], (i + 1 < v.size()) ? "," : "");
        if (i % 16 == 15 || i + 1 == v.size()) fprintf(f, "\n");
    }
    fprintf(f, "};\n\n");
}

static void EmitFont(FILE* f, const BakedFont& bf) {
    fprintf(f, "inline const uint32_t kFont%sHeight = %d;\n", bf.name.c_str(), bf.height);
    fprintf(f, "inline const uint8_t kFont%sWidths[95] = {\n    ", bf.name.c_str());
    for (int i = 0; i < 95; i++) fprintf(f, "%u%s", bf.widths[i], i < 94 ? "," : "");
    fprintf(f, "\n};\n");
    fprintf(f, "inline const uint8_t kFont%sAdvances[95] = {\n    ", bf.name.c_str());
    for (int i = 0; i < 95; i++) fprintf(f, "%u%s", bf.advances[i], i < 94 ? "," : "");
    fprintf(f, "\n};\n");
    fprintf(f, "inline const uint32_t kFont%sOffsets[95] = {\n    ", bf.name.c_str());
    for (int i = 0; i < 95; i++) fprintf(f, "%u%s", bf.offsets[i], i < 94 ? "," : "");
    fprintf(f, "\n};\n");
    std::string decl = "inline const uint8_t kFont" + bf.name + "Data";
    EmitArray(f, decl.c_str(), bf.packed);
}

int main(int argc, char** argv) {
    if (argc < 2) {
        fprintf(stderr, "Usage: %s <out_UiAssets.h>\n", argv[0]);
        return 1;
    }

    // 4K crisp fonts matched to our finalized v2 mockups (1600p * 2.4):
    // Main row body: AvenirNext-Regular 33.5pt (44px box)
    // Title / Selected / Toast title: AvenirNext-Medium 36pt (48px box)
    // Small (sections, values, descriptions, counter): AvenirNext-Medium 27pt (36px box)
    // Condensed (bottom prompts, L1/R1 bumpers): DINCondensed-Bold 37pt (44px box)
    BakedFont fMain  = BakeFont("Main",  "AvenirNext-Regular", 33.5, 44, 33, 0);
    BakedFont fTitle = BakeFont("Title", "AvenirNext-Medium",  36.5, 48, 36, 0);
    BakedFont fSmall = BakeFont("Small", "AvenirNext-Medium",  27.0, 36, 27, 0);
    BakedFont fCond  = BakeFont("Cond",  "DINCondensed-Bold",  37.0, 44, 34, 1);
    BakedFont fMicro = BakeFont("Micro", "AvenirNext-DemiBold",20.5, 28, 21, 0);

    // Compact VI hollow outline logo (96x68 at 4K = 40x28 at 1600p)
    const int kLogoW = 96, kLogoH = 68;
    std::vector<uint8_t> logoGray;
    {
        CGContextRef ctx = MakeGrayCtx(kLogoW, kLogoH, logoGray);
        DrawLogoVI(ctx, kLogoW, kLogoH);
        CGContextRelease(ctx);
    }
    auto logoPk = Pack4(logoGray);

    // 76 icon IDs (0..75), 2 variants each (line, solid), 40x40 px (800 bytes/variant)
    const int kIconSz = 40, kIconCount = 76;
    std::vector<uint8_t> allIconsPk;
    std::vector<std::vector<uint8_t>> iconPreviewGray;
    for (int id = 0; id < kIconCount; id++) {
        for (int v = 0; v < 2; v++) {
            std::vector<uint8_t> g;
            CGContextRef ctx = MakeGrayCtx(kIconSz, kIconSz, g);
            if (id > 0) DrawIcon(ctx, id, v == 1, kIconSz);
            CGContextRelease(ctx);
            if (argc >= 3) iconPreviewGray.push_back(g);
            auto pk = Pack4(g);
            allIconsPk.insert(allIconsPk.end(), pk.begin(), pk.end());
        }
    }

    // PlayStation circle buttons (0=Cross, 1=Circle, 2=Square, 3=Triangle), 46x46 for bottom prompts
    const int kBtnSz = 46;
    const int kPromptBtnWhich[4] = { 0, 1, 2, 5 };
    std::vector<uint8_t> allBtnsPk;
    for (int b = 0; b < 4; b++) {
        std::vector<uint8_t> g;
        CGContextRef ctx = MakeGrayCtx(kBtnSz, kBtnSz, g);
        DrawPsButton(ctx, kPromptBtnWhich[b], kBtnSz);
        CGContextRelease(ctx);
        auto pk = Pack4(g);
        allBtnsPk.insert(allBtnsPk.end(), pk.begin(), pk.end());
    }

    // Compact inline PlayStation circle buttons (0=Cross, 1=Circle, 2=Square, 3=L3, 4=R3), 34x34
    const int kBtnInlineSz = 34;
    std::vector<uint8_t> allBtnsInlinePk;
    std::vector<std::vector<uint8_t>> btnInlinePreviewGray;
    for (int b = 0; b < 5; b++) {
        std::vector<uint8_t> g;
        CGContextRef ctx = MakeGrayCtx(kBtnInlineSz, kBtnInlineSz, g);
        DrawPsButton(ctx, b, kBtnInlineSz);
        CGContextRelease(ctx);
        if (argc >= 3) btnInlinePreviewGray.push_back(g);
        auto pk = Pack4(g);
        allBtnsInlinePk.insert(allBtnsInlinePk.end(), pk.begin(), pk.end());
    }

    // DualSense 4-arm D-Pad Right icon (38x38) for Welcome Toast controls
    const int kDpadRightSz = 38;
    std::vector<uint8_t> dpadRightGray;
    {
        CGContextRef ctx = MakeGrayCtx(kDpadRightSz, kDpadRightSz, dpadRightGray);
        DrawDpadRight(ctx, kDpadRightSz);
        CGContextRelease(ctx);
    }
    auto dpadRightPk = Pack4(dpadRightGray);

    // D-Pad Left/Right pill (72x46)
    const int kDpadW = 72, kDpadH = 46;
    std::vector<uint8_t> dpadGray;
    {
        CGContextRef ctx = MakeGrayCtx(kDpadW, kDpadH, dpadGray);
        DrawDpadLr(ctx, kDpadW, kDpadH);
        CGContextRelease(ctx);
    }
    auto dpadPk = Pack4(dpadGray);

    // Chevrons Left & Right (18x26)
    const int kChevW = 18, kChevH = 26;
    std::vector<uint8_t> chevRG, chevLG;
    {
        CGContextRef ctx = MakeGrayCtx(kChevW, kChevH, chevRG);
        DrawChev(ctx, true, kChevW, kChevH);
        CGContextRelease(ctx);
    }
    {
        CGContextRef ctx = MakeGrayCtx(kChevW, kChevH, chevLG);
        DrawChev(ctx, false, kChevW, kChevH);
        CGContextRelease(ctx);
    }
    auto chevRPk = Pack4(chevRG);
    auto chevLPk = Pack4(chevLG);

    // 5-point solid wanted star (32x32)
    const int kStarSz = 32;
    std::vector<uint8_t> starGray;
    {
        CGContextRef ctx = MakeGrayCtx(kStarSz, kStarSz, starGray);
        CGContextSetGrayFillColor(ctx, 1.0, 1.0);
        DrawStarPath(ctx, kStarSz * 0.5, kStarSz * 0.52, kStarSz * 0.45, kStarSz * 0.20);
        CGContextFillPath(ctx);
        CGContextRelease(ctx);
    }
    auto starPk = Pack4(starGray);

    FILE* f = fopen(argv[1], "w");
    if (!f) { perror("fopen"); return 1; }
    fprintf(f, "#pragma once\n#include <stdint.h>\n\nnamespace UiAssets {\n\n");
    EmitFont(f, fMain);
    EmitFont(f, fTitle);
    EmitFont(f, fSmall);
    EmitFont(f, fCond);
    EmitFont(f, fMicro);

    fprintf(f, "inline const uint32_t kLogoVIW = %d, kLogoVIH = %d;\n", kLogoW, kLogoH);
    EmitArray(f, "inline const uint8_t kLogoVIData", logoPk);

    fprintf(f, "inline const uint32_t kIconSize = %d, kIconStrideBytes = %d, kIconCount = %d;\n",
            kIconSz, (kIconSz * kIconSz + 1) / 2, kIconCount);
    EmitArray(f, "inline const uint8_t kIconData", allIconsPk);

    fprintf(f, "inline const uint32_t kBtnSize = %d, kBtnStrideBytes = %d;\n",
            kBtnSz, (kBtnSz * kBtnSz + 1) / 2);
    EmitArray(f, "inline const uint8_t kBtnData", allBtnsPk);

    fprintf(f, "inline const uint32_t kBtnInlineSize = %d, kBtnInlineStrideBytes = %d;\n",
            kBtnInlineSz, (kBtnInlineSz * kBtnInlineSz + 1) / 2);
    EmitArray(f, "inline const uint8_t kBtnInlineData", allBtnsInlinePk);

    fprintf(f, "inline const uint32_t kDpadW = %d, kDpadH = %d;\n", kDpadW, kDpadH);
    EmitArray(f, "inline const uint8_t kDpadData", dpadPk);

    fprintf(f, "inline const uint32_t kDpadRightSize = %d;\n", kDpadRightSz);
    EmitArray(f, "inline const uint8_t kDpadRightData", dpadRightPk);

    fprintf(f, "inline const uint32_t kChevW = %d, kChevH = %d;\n", kChevW, kChevH);
    EmitArray(f, "inline const uint8_t kChevRightData", chevRPk);
    EmitArray(f, "inline const uint8_t kChevLeftData", chevLPk);

    fprintf(f, "inline const uint32_t kStarSize = %d;\n", kStarSz);
    EmitArray(f, "inline const uint8_t kStarData", starPk);

    fprintf(f, "} // namespace UiAssets\n");
    fclose(f);

    if (argc >= 3) {
        // Export crisp contact sheet PNG of all 55 icons (line on plum + solid on frost) + inline PS buttons
        const int cols = 8;
        const int iconRows = ((kIconCount - 1) + cols - 1) / cols;
        const int rows = iconRows + 1;
        const int cellW = 148, cellH = 88;
        const int imgW = cols * cellW + 24, imgH = rows * cellH + 24;
        std::vector<uint8_t> rgba((size_t)imgW * imgH * 4, 0);
        for (int i = 0; i < imgW * imgH; i++) {
            rgba[i * 4 + 0] = 28; rgba[i * 4 + 1] = 26; rgba[i * 4 + 2] = 36; rgba[i * 4 + 3] = 255;
        }
        auto fillRect = [&](int rx, int ry, int rw, int rh, uint8_t r, uint8_t g, uint8_t b) {
            for (int y = ry; y < ry + rh && y < imgH; y++) {
                if (y < 0) continue;
                for (int x = rx; x < rx + rw && x < imgW; x++) {
                    if (x < 0) continue;
                    size_t o = ((size_t)y * imgW + x) * 4;
                    rgba[o] = r; rgba[o + 1] = g; rgba[o + 2] = b; rgba[o + 3] = 255;
                }
            }
        };
        auto blit = [&](const std::vector<uint8_t>& mask, int mw, int mh, int ox, int oy, uint8_t r, uint8_t g, uint8_t b) {
            for (int y = 0; y < mh; y++) {
                int dy = oy + y; if (dy < 0 || dy >= imgH) continue;
                for (int x = 0; x < mw; x++) {
                    int dx = ox + x; if (dx < 0 || dx >= imgW) continue;
                    uint8_t a = mask[(size_t)y * mw + x];
                    if (!a) continue;
                    size_t o = ((size_t)dy * imgW + dx) * 4;
                    uint32_t inv = 255u - a;
                    rgba[o + 0] = (uint8_t)((rgba[o + 0] * inv + r * a + 127u) / 255u);
                    rgba[o + 1] = (uint8_t)((rgba[o + 1] * inv + g * a + 127u) / 255u);
                    rgba[o + 2] = (uint8_t)((rgba[o + 2] * inv + b * a + 127u) / 255u);
                }
            }
        };
        for (int id = 1; id < kIconCount; id++) {
            int idx = id - 1;
            int cx = 12 + (idx % cols) * cellW;
            int cy = 12 + (idx / cols) * cellH;
            fillRect(cx + 4,  cy + 4, 66, 66, 44, 42, 56);    // dark plum unselected cell
            fillRect(cx + 74, cy + 4, 66, 66, 240, 239, 245); // light frost selected cell
            blit(iconPreviewGray[(size_t)id * 2 + 0], kIconSz, kIconSz, cx + 17, cy + 17, 238, 237, 243);
            blit(iconPreviewGray[(size_t)id * 2 + 1], kIconSz, kIconSz, cx + 87, cy + 17, 26, 25, 35);
        }
        // Bottom row: inline PS buttons (Cross, Circle, Square, L3, R3) + D-Pad Right on both dark plum & light frost
        for (int b = 0; b < 5; b++) {
            int cx = 12 + b * cellW;
            int cy = 12 + iconRows * cellH;
            fillRect(cx + 4,  cy + 4, 66, 66, 44, 42, 56);
            fillRect(cx + 74, cy + 4, 66, 66, 240, 239, 245);
            blit(btnInlinePreviewGray[b], kBtnInlineSz, kBtnInlineSz, cx + 20, cy + 20, 238, 237, 243);
            blit(btnInlinePreviewGray[b], kBtnInlineSz, kBtnInlineSz, cx + 90, cy + 20, 26, 25, 35);
        }
        {
            int cx = 12 + 5 * cellW;
            int cy = 12 + iconRows * cellH;
            fillRect(cx + 4,  cy + 4, 66, 66, 44, 42, 56);
            fillRect(cx + 74, cy + 4, 66, 66, 240, 239, 245);
            blit(dpadRightGray, kDpadRightSz, kDpadRightSz, cx + 18, cy + 18, 238, 237, 243);
            blit(dpadRightGray, kDpadRightSz, kDpadRightSz, cx + 88, cy + 18, 26, 25, 35);
        }
        CGColorSpaceRef cs = CGColorSpaceCreateDeviceRGB();
        CGContextRef pctx = CGBitmapContextCreate(rgba.data(), imgW, imgH, 8, imgW * 4, cs,
            kCGImageAlphaPremultipliedLast | kCGBitmapByteOrder32Big);
        CGImageRef img = CGBitmapContextCreateImage(pctx);
        CFStringRef pathStr = CFStringCreateWithCString(kCFAllocatorDefault, argv[2], kCFStringEncodingUTF8);
        CFURLRef url = CFURLCreateWithFileSystemPath(kCFAllocatorDefault, pathStr, kCFURLPOSIXPathStyle, false);
        CGImageDestinationRef dest = CGImageDestinationCreateWithURL(url, CFSTR("public.png"), 1, nullptr);
        if (dest) {
            CGImageDestinationAddImage(dest, img, nullptr);
            CGImageDestinationFinalize(dest);
            CFRelease(dest);
        }
        CFRelease(url); CFRelease(pathStr); CGImageRelease(img); CGContextRelease(pctx); CGColorSpaceRelease(cs);
        printf("Wrote preview sheet: %s\n", argv[2]);
    }

    size_t totalBytes = fMain.packed.size() + fTitle.packed.size() + fSmall.packed.size() + fCond.packed.size() +
                        fMicro.packed.size() + logoPk.size() + allIconsPk.size() + allBtnsPk.size() +
                        allBtnsInlinePk.size() + dpadPk.size() + chevRPk.size() + chevLPk.size() + starPk.size();
    printf("Baked UiAssets.h cleanly (%zu KB total packed masks)\n", totalBytes / 1024);
    return 0;
}
