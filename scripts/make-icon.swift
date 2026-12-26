// Draws the icon of one of our apps: a chip, with an arrow for the converter or a download arrow for the installer.
// Usage: make-icon converter|installer OUT.iconset
//        make-icon background OUT.tiff        the picture behind the installer on its disk image
import AppKit

let kind = CommandLine.arguments[1], out = CommandLine.arguments[2]

if kind == "background" {       // 540 x 420 points: a little higher than the window, for Finders that show more bars, for normal and sharp screens in one file
    let reps = [1, 2].map { (k: Int) -> NSBitmapImageRep in
        let r = NSBitmapImageRep(bitmapDataPlanes: nil, pixelsWide: 540 * k, pixelsHigh: 420 * k, bitsPerSample: 8, samplesPerPixel: 4,
                                 hasAlpha: true, isPlanar: false, colorSpaceName: .deviceRGB, bytesPerRow: 0, bitsPerPixel: 0)!
        r.size = NSSize(width: 540, height: 420)
        NSGraphicsContext.current = NSGraphicsContext(bitmapImageRep: r)
        NSGradient(starting: NSColor(white: 1, alpha: 1), ending: NSColor(red: 0.88, green: 0.94, blue: 0.94, alpha: 1))!.draw(in: NSRect(x: 0, y: 0, width: 540, height: 420), angle: -90)
        let p = NSMutableParagraphStyle(); p.alignment = .center
        func text(_ s: String, _ y: CGFloat, _ size: CGFloat, _ w: NSFont.Weight, _ grey: CGFloat) {
            s.draw(in: NSRect(x: 20, y: y, width: 500, height: size * 1.5), withAttributes: [.font: NSFont.systemFont(ofSize: size, weight: w),
                .foregroundColor: NSColor(white: grey, alpha: 1), .paragraphStyle: p])
        }
        text("Double-click to install", 114, 20, .semibold, 0.15)
        text("For Intel Macs with macOS 26", 90, 13, .regular, 0.4)
        NSGraphicsContext.current!.flushGraphics()
        return r
    }
    try! NSBitmapImageRep.representationOfImageReps(in: reps, using: .tiff, properties: [.compressionMethod: NSBitmapImageRep.TIFFCompression.lzw.rawValue])!
        .write(to: URL(fileURLWithPath: out))
    exit(0)
}
try! FileManager.default.createDirectory(atPath: out, withIntermediateDirectories: true)

func draw(_ px: Int) -> Data {
    let rep = NSBitmapImageRep(bitmapDataPlanes: nil, pixelsWide: px, pixelsHigh: px, bitsPerSample: 8, samplesPerPixel: 4,
                               hasAlpha: true, isPlanar: false, colorSpaceName: .deviceRGB, bytesPerRow: 0, bitsPerPixel: 0)!
    let g = NSGraphicsContext(bitmapImageRep: rep)!
    NSGraphicsContext.current = g
    let c = g.cgContext
    c.scaleBy(x: CGFloat(px) / 1024, y: CGFloat(px) / 1024)
    let body = CGPath(roundedRect: CGRect(x: 100, y: 100, width: 824, height: 824), cornerWidth: 185, cornerHeight: 185, transform: nil)
    c.saveGState()
    c.setShadow(offset: CGSize(width: 0, height: -10), blur: 24, color: NSColor.black.withAlphaComponent(0.35).cgColor)
    c.addPath(body); c.setFillColor(NSColor.black.cgColor); c.fillPath()
    c.restoreGState()
    c.saveGState()
    c.addPath(body); c.clip()
    let top = kind == "installer" ? NSColor(red: 0.16, green: 0.72, blue: 0.62, alpha: 1) : NSColor(red: 0.36, green: 0.55, blue: 1.0, alpha: 1)
    let bottom = kind == "installer" ? NSColor(red: 0.04, green: 0.36, blue: 0.44, alpha: 1) : NSColor(red: 0.27, green: 0.20, blue: 0.76, alpha: 1)
    c.drawLinearGradient(CGGradient(colorsSpace: CGColorSpaceCreateDeviceRGB(), colors: [top.cgColor, bottom.cgColor] as CFArray, locations: [0, 1])!,
                         start: CGPoint(x: 0, y: 924), end: CGPoint(x: 0, y: 100), options: [])
    c.restoreGState()
    c.setFillColor(NSColor.white.withAlphaComponent(0.92).cgColor)          // pins and chip
    for k in 0..<4 {
        let p = 366 + CGFloat(k) * 84
        for r in [CGRect(x: p, y: 706, width: 40, height: 80), CGRect(x: p, y: 238, width: 40, height: 80),
                  CGRect(x: 238, y: p, width: 80, height: 40), CGRect(x: 706, y: p, width: 80, height: 40)] {
            c.addPath(CGPath(roundedRect: r, cornerWidth: 16, cornerHeight: 16, transform: nil))
        }
    }
    c.addPath(CGPath(roundedRect: CGRect(x: 300, y: 300, width: 424, height: 424), cornerWidth: 72, cornerHeight: 72, transform: nil))
    c.fillPath()
    c.setStrokeColor(bottom.cgColor); c.setLineWidth(52); c.setLineCap(.round); c.setLineJoin(.round)
    if kind == "installer" {
        c.move(to: CGPoint(x: 512, y: 640)); c.addLine(to: CGPoint(x: 512, y: 440))
        c.move(to: CGPoint(x: 422, y: 524)); c.addLine(to: CGPoint(x: 512, y: 434)); c.addLine(to: CGPoint(x: 602, y: 524))
        c.move(to: CGPoint(x: 412, y: 368)); c.addLine(to: CGPoint(x: 612, y: 368))
    } else {
        c.move(to: CGPoint(x: 402, y: 512)); c.addLine(to: CGPoint(x: 616, y: 512))
        c.move(to: CGPoint(x: 526, y: 608)); c.addLine(to: CGPoint(x: 622, y: 512)); c.addLine(to: CGPoint(x: 526, y: 416))
    }
    c.strokePath()
    g.flushGraphics()
    return rep.representation(using: .png, properties: [:])!
}
for s in [16, 32, 128, 256, 512] {
    try! draw(s).write(to: URL(fileURLWithPath: "\(out)/icon_\(s)x\(s).png"))
    try! draw(2 * s).write(to: URL(fileURLWithPath: "\(out)/icon_\(s)x\(s)@2x.png"))
}
