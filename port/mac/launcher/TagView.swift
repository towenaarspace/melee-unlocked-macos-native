// The name tags in their Windows looks (launcher_yglobby.cpp draw_tag; the numbers are port/app/launcher_tag_look.h's):
// the band of colours flowing through the tag, his turning gear and rare shine, her beating heart, the red shine, the
// Wii plate. Redrawn on a 50 ms timeline while on screen, as the Windows launcher's timer does.
// SPDX-License-Identifier: GPL-2.0-or-later
import SwiftUI

enum TagLook {
  static let rainbow: [UInt32] = [0xFF5F6D, 0xFFC371, 0xF9F871, 0x5EE7A0, 0x5BC0FF, 0xA17BFF, 0xFF5FD2, 0xFF5F6D]
  static let gearBase: [UInt32] = [0x7B4FD0, 0xA855FF, 0xFF5FD2, 0x5BC0FF, 0xA855FF, 0x7B4FD0, 0xA855FF, 0x7B4FD0]
  static let gearGold: [UInt32] = [0x7B4FD0, 0xA17BFF, 0xFF5FD2, 0xFFC371, 0xFFE08A, 0xA17BFF, 0x7B4FD0, 0x7B4FD0]
  static let gearSoft: [UInt32] = [0xF07C86, 0xFFCE8C, 0xF5F38E, 0x83E8B4, 0x7FCBFF, 0xB497FF, 0xFF7FDB, 0xF07C86]
  static let hers: [UInt32] = [0x8B5CF6, 0xA855FF, 0xD27BFF, 0xFF8FD0, 0xD27BFF, 0xA855FF, 0x8B5CF6, 0x8B5CF6]
  static let purplePink: [UInt32] = [0x7B4FD0, 0xD46BC3, 0x7B4FD0]
  static func color(_ v: UInt32, _ a: Double = 1) -> Color {
    Color(red: Double((v >> 16) & 255) / 255, green: Double((v >> 8) & 255) / 255, blue: Double(v & 255) / 255, opacity: a)
  }
  static func mix(_ a: UInt32, _ b: UInt32, _ t: Double) -> UInt32 {
    func ch(_ s: UInt32) -> UInt32 { let x = Double((a >> s) & 255), y = Double((b >> s) & 255); return UInt32((x + (y - x) * t).rounded()) << s }
    return ch(16) | ch(8) | ch(0)
  }
  static func ink(_ style: Int) -> UInt32 {
    switch style { case 207, 14: return 0x1B1424; case 7: return 0xD6BFFF; case 15: return 0xFFF2FB; case 123: return 0xFFE3F6
    case 300: return 0xFFFFFF; case 100: return 0x1F0607; case 400: return 0x8A8F94; default: return 0xE8DCFF }
  }
  static func lead(_ style: Int, _ h: Double) -> Double { style == 123 || style == 207 ? h * 0.72 : 0 }
  /// His gear look's colours now, and whether the rare shine runs (once in about six 45-second windows).
  static func gear(_ t: Double) -> ([UInt32], Double?) {
    let win = UInt64(t / 45)
    var h = win &* 0x9E3779B97F4A7C15; h ^= h >> 29; h = h &* 0xBF58476D1CE4E5B9; h ^= h >> 32
    let inWin = t.truncatingRemainder(dividingBy: 45)
    let alt = h % 3 == 0 ? gearGold : h % 3 == 1 ? gearSoft : gearBase
    var k = 0.0
    if h % 4 != 3 && inWin >= 37 { k = inWin < 38.5 ? (inWin - 37) / 1.5 : inWin > 43.5 ? (45 - inWin) / 1.5 : 1 }
    let shine = inWin >= 20 && inWin < 21.2 && (h >> 8) % 6 == 0 ? (inWin - 20) / 1.2 : nil
    return (zip(gearBase, alt).map { mix($0, $1, k) }, shine)
  }
  static func heart(_ t: Double) -> Double {
    let ph = (t / 1.4).truncatingRemainder(dividingBy: 1)
    return ph < 0.15 ? 1 + 0.25 * ph / 0.15 : ph < 0.30 ? 1.25 - 0.25 * (ph - 0.15) / 0.15
         : ph < 0.45 ? 1 + 0.15 * (ph - 0.30) / 0.15 : ph < 0.60 ? 1.15 - 0.15 * (ph - 0.45) / 0.15 : 1
  }
}

struct TagView: View {
  let word: String, style: Int
  var height: CGFloat = 14
  var body: some View {
    let font = Font.system(size: height * 0.72, weight: .bold)
    let textW = (word as NSString).size(withAttributes: [.font: NSFont.systemFont(ofSize: height * 0.72, weight: .bold)]).width
    let w = textW + 10 + TagLook.lead(style, height)
    TimelineView(.periodic(from: .now, by: 0.05)) { ctx in
      frame(ctx.date.timeIntervalSince1970.truncatingRemainder(dividingBy: 3600), font, w)
    }
    .frame(width: w, height: height)
  }
  /// The tag at one moment t (seconds): what the timeline redraws every 50 ms, and what the frame test renders.
  func frame(_ t: Double, _ font: Font, _ w: Double) -> some View {
    Canvas { g, size in draw(g, size, t) }
      .overlay(alignment: .center) {
        Text(word).font(font).foregroundStyle(textStyle(t, w))
          .padding(.leading, TagLook.lead(style, height)).offset(y: height * 0.02)
      }
  }
  /// Tests only: the tag at moment t as a picture (the frames must differ for an animated look).
  @MainActor func picture(at t: Double, scale: CGFloat = 4) -> CGImage? {
    let font = Font.system(size: height * 0.72, weight: .bold)
    let w = (word as NSString).size(withAttributes: [.font: NSFont.systemFont(ofSize: height * 0.72, weight: .bold)]).width + 10 + TagLook.lead(style, height)
    let r = ImageRenderer(content: frame(t, font, w).frame(width: w, height: height))
    r.scale = scale
    return r.cgImage
  }
  func band(_ cols: [UInt32], _ w: Double, _ t: Double, _ period: Double) -> GraphicsContext.Shading {
    let span = w * 2, shift = (t / period).truncatingRemainder(dividingBy: 1) * span
    // Two copies of the band side by side cover the tag wherever the slide is (the repeating CSS gradient).
    var stops: [Gradient.Stop] = []
    for copy in 0..<2 { for (i, c) in cols.enumerated() { stops.append(.init(color: TagLook.color(c), location: (Double(copy) + Double(i) / Double(cols.count - 1)) / 2)) } }
    return .linearGradient(Gradient(stops: stops), startPoint: CGPoint(x: -shift, y: 0), endPoint: CGPoint(x: -shift + span * 2, y: 0))
  }
  func textStyle(_ t: Double, _ w: Double) -> AnyShapeStyle {
    if style == 5 {   // the rainbow letters
      // flowing (3 s), as the other bands: two copies of the rainbow, each twice the tag's width, sliding left
      let shift = (t / 3).truncatingRemainder(dividingBy: 1) * 2
      var stops: [Gradient.Stop] = []
      let cols = TagLook.rainbow
      for copy in 0..<2 { for (i, c) in cols.enumerated() { stops.append(.init(color: TagLook.color(c), location: (Double(copy) + Double(i) / Double(cols.count - 1)) / 2)) } }
      return AnyShapeStyle(LinearGradient(stops: stops, startPoint: UnitPoint(x: -shift, y: 0.5), endPoint: UnitPoint(x: -shift + 4, y: 0.5)))
    }
    return AnyShapeStyle(TagLook.color(TagLook.ink(style)))
  }
  func draw(_ g: GraphicsContext, _ size: CGSize, _ t: Double) {
    let w = size.width, h = size.height, rect = CGRect(origin: .zero, size: size)
    let rad = style == 68 ? h / 2 : h * 0.29, edge = max(1, h / 9.5)
    let outer = Path(roundedRect: rect, cornerRadius: rad)
    let ring = Path(roundedRect: rect.insetBy(dx: edge / 2, dy: edge / 2), cornerRadius: max(0, rad - edge / 2))
    func sweep(_ ph: Double, _ alpha: Double) {
      let bw = w * 0.4, bx = -w * 0.6 + ph * w * 1.9
      var c = g; c.clip(to: outer)
      c.fill(Path(CGRect(x: bx, y: 0, width: bw, height: h)),
             with: .linearGradient(Gradient(colors: [.white.opacity(0), .white.opacity(alpha), .white.opacity(0)]), startPoint: CGPoint(x: bx, y: 0), endPoint: CGPoint(x: bx + bw, y: 0)))
    }
    switch style {
    case 5: break
    case 6, 68: g.stroke(ring, with: band(TagLook.rainbow, w, t, 3), lineWidth: edge)
    case 207:
      let (cols, shine) = TagLook.gear(t)
      g.fill(outer, with: band(cols, w, t, 4))
      if let shine { sweep(shine, 150.0 / 255) }
      var gear = g   // the gear, one turn every 2.4 s
      gear.translateBy(x: h * 0.48, y: h * 0.5)
      gear.rotate(by: .degrees((t / 2.4 * 360).truncatingRemainder(dividingBy: 360)))
      gear.draw(Text(Image(systemName: "gearshape.fill")).font(.system(size: h * 0.66)).foregroundColor(TagLook.color(0x1B1424)), at: .zero)
    case 7:
      g.fill(outer, with: .color(TagLook.color(TagLook.mix(0x2A2140, 0x9363D6, 0.32))))
      let ph = (t / 2.6).truncatingRemainder(dividingBy: 1)
      if ph > 0.6 { sweep((ph - 0.6) / 0.4, 140.0 / 255) }
    case 14:
      g.fill(outer, with: band(TagLook.rainbow, w, t, 6))
      g.fill(outer, with: .color(.black.opacity(38.0 / 255)))
    case 15: g.fill(outer, with: band(TagLook.purplePink, w, t, 4))
    case 123:
      g.fill(outer, with: band(TagLook.hers, w, t, 5))
      let hs = h * 0.42 * TagLook.heart(t), cx = h * 0.48, cy = h * 0.53
      var heart = Path()
      heart.move(to: CGPoint(x: cx, y: cy + hs * 0.55))
      heart.addCurve(to: CGPoint(x: cx, y: cy - hs * 0.30), control1: CGPoint(x: cx - hs * 0.9, y: cy - hs * 0.05), control2: CGPoint(x: cx - hs * 0.55, y: cy - hs * 0.75))
      heart.addCurve(to: CGPoint(x: cx, y: cy + hs * 0.55), control1: CGPoint(x: cx + hs * 0.55, y: cy - hs * 0.75), control2: CGPoint(x: cx + hs * 0.9, y: cy - hs * 0.05))
      g.fill(heart, with: .color(TagLook.color(0xFF8FD0)))
    case 300:
      g.fill(outer, with: .linearGradient(Gradient(colors: [TagLook.color(0xFF5A5F), TagLook.color(0xB81E25)]), startPoint: .zero, endPoint: CGPoint(x: 0, y: h)))
      let sx = -h + (t * 0.6).truncatingRemainder(dividingBy: 1.6) / 1.6 * (w + 2 * h)
      var glint = Path()
      glint.move(to: CGPoint(x: sx, y: h)); glint.addLine(to: CGPoint(x: sx + h * 0.5, y: 0))
      glint.addLine(to: CGPoint(x: sx + h * 1.2, y: 0)); glint.addLine(to: CGPoint(x: sx + h * 0.7, y: h)); glint.closeSubpath()
      var c = g; c.clip(to: outer); c.fill(glint, with: .color(.white.opacity(110.0 / 255)))
    case 400:
      g.fill(outer, with: .linearGradient(Gradient(colors: [TagLook.color(0xFFFFFF), TagLook.color(0xDDE2E6)]), startPoint: .zero, endPoint: CGPoint(x: 0, y: h)))
      g.stroke(ring, with: .color(TagLook.color(0x34BEED)), lineWidth: edge)
    case 100:
      g.fill(outer, with: .linearGradient(Gradient(colors: [TagLook.color(0xF0484B), TagLook.color(0xC8262C)]), startPoint: .zero, endPoint: CGPoint(x: 0, y: h)))
    default:   // a turning purple / pink / blue edge
      let a = Angle.degrees((t * 120).truncatingRemainder(dividingBy: 360))
      g.stroke(ring, with: .conicGradient(Gradient(colors: [TagLook.color(0x9363D6), TagLook.color(0xFF8FD0), TagLook.color(0x5BC0FF), TagLook.color(0x9363D6)]),
                                           center: CGPoint(x: w / 2, y: h / 2), angle: a), lineWidth: edge)
    }
  }
}
