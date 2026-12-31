import AppKit
import Foundation

let size = 1024
let outDir = CommandLine.arguments.count > 1
    ? CommandLine.arguments[1]
    : FileManager.default.currentDirectoryPath

func color(_ hex: UInt32, _ alpha: CGFloat = 1) -> NSColor {
    NSColor(
        calibratedRed: CGFloat((hex >> 16) & 0xFF) / 255,
        green: CGFloat((hex >> 8) & 0xFF) / 255,
        blue: CGFloat(hex & 0xFF) / 255,
        alpha: alpha
    )
}

func makeBitmap() -> NSBitmapImageRep {
    let rep = NSBitmapImageRep(
        bitmapDataPlanes: nil,
        pixelsWide: size,
        pixelsHigh: size,
        bitsPerSample: 8,
        samplesPerPixel: 4,
        hasAlpha: true,
        isPlanar: false,
        colorSpaceName: .deviceRGB,
        bytesPerRow: 0,
        bitsPerPixel: 0
    )!
    rep.size = NSSize(width: size, height: size)
    return rep
}

func save(_ rep: NSBitmapImageRep, _ name: String) {
    let data = rep.representation(using: .png, properties: [:])!
    let url = URL(fileURLWithPath: outDir).appendingPathComponent(name)
    try! data.write(to: url)
}

func drawBackground(_ ctx: CGContext) {
    let colors = [color(0x0E5256).cgColor, color(0x083436).cgColor] as CFArray
    let space = CGColorSpaceCreateDeviceRGB()
    let gradient = CGGradient(colorsSpace: space, colors: colors, locations: [0, 1])!
    ctx.drawLinearGradient(
        gradient,
        start: CGPoint(x: 512, y: 1024),
        end: CGPoint(x: 512, y: 0),
        options: []
    )
    ctx.setFillColor(color(0x1C6E72, 0.35).cgColor)
    ctx.fillEllipse(in: CGRect(x: 196, y: 210, width: 632, height: 632))
}

func drawBook(_ ctx: CGContext, scale: CGFloat, dy: CGFloat) {
    ctx.saveGState()
    ctx.translateBy(x: 512, y: 470 + dy)
    ctx.scaleBy(x: scale, y: scale)

    // Cover under the pages.
    ctx.setFillColor(color(0x0A2E31).cgColor)
    let cover = CGMutablePath()
    cover.move(to: CGPoint(x: -268, y: -168))
    cover.addLine(to: CGPoint(x: -18, y: -198))
    cover.addLine(to: CGPoint(x: 18, y: -198))
    cover.addLine(to: CGPoint(x: 268, y: -168))
    cover.addLine(to: CGPoint(x: 248, y: 176))
    cover.addLine(to: CGPoint(x: 16, y: 206))
    cover.addLine(to: CGPoint(x: -16, y: 206))
    cover.addLine(to: CGPoint(x: -248, y: 176))
    cover.closeSubpath()
    ctx.addPath(cover)
    ctx.fillPath()

    func page(left: Bool) {
        let path = CGMutablePath()
        if left {
            path.move(to: CGPoint(x: -236, y: -148))
            path.addLine(to: CGPoint(x: -8, y: -176))
            path.addLine(to: CGPoint(x: -8, y: 178))
            path.addLine(to: CGPoint(x: -220, y: 154))
        } else {
            path.move(to: CGPoint(x: 236, y: -148))
            path.addLine(to: CGPoint(x: 8, y: -176))
            path.addLine(to: CGPoint(x: 8, y: 178))
            path.addLine(to: CGPoint(x: 220, y: 154))
        }
        path.closeSubpath()
        ctx.setFillColor(color(left ? 0xF7F1E6 : 0xF3EBDD).cgColor)
        ctx.addPath(path)
        ctx.fillPath()

        ctx.setStrokeColor(color(0xD9CBB4, 0.9).cgColor)
        ctx.setLineWidth(5)
        ctx.setLineCap(.round)
        let lines = left ? -1 : 1
        for i in 0..<5 {
            let y = CGFloat(-78 + i * 42)
            ctx.move(to: CGPoint(x: CGFloat(lines) * 42, y: y))
            ctx.addLine(to: CGPoint(x: CGFloat(lines) * 168, y: y + CGFloat(lines) * 6))
            ctx.strokePath()
        }
    }
    page(left: true)
    page(left: false)

    ctx.setStrokeColor(color(0xC4A574).cgColor)
    ctx.setLineWidth(8)
    ctx.move(to: CGPoint(x: 0, y: -176))
    ctx.addLine(to: CGPoint(x: 0, y: 178))
    ctx.strokePath()

    // Bookmark ribbon.
    ctx.setFillColor(color(0xE0A24A).cgColor)
    let ribbon = CGMutablePath()
    ribbon.move(to: CGPoint(x: 86, y: 168))
    ribbon.addLine(to: CGPoint(x: 116, y: 164))
    ribbon.addLine(to: CGPoint(x: 116, y: -18))
    ribbon.addLine(to: CGPoint(x: 101, y: -2))
    ribbon.addLine(to: CGPoint(x: 86, y: -18))
    ribbon.closeSubpath()
    ctx.addPath(ribbon)
    ctx.fillPath()

    ctx.restoreGState()
}

func drawMoon(_ ctx: CGContext, scale: CGFloat, dy: CGFloat, cut: NSColor?) {
    ctx.saveGState()
    ctx.translateBy(x: 548, y: 768 + dy)
    ctx.scaleBy(x: scale, y: scale)
    ctx.setFillColor(color(0xF2C56B).cgColor)
    ctx.fillEllipse(in: CGRect(x: -78, y: -78, width: 156, height: 156))
    if let cut {
        ctx.setFillColor(cut.cgColor)
        ctx.fillEllipse(in: CGRect(x: -28, y: -62, width: 148, height: 148))
    } else {
        ctx.setBlendMode(.destinationOut)
        ctx.setFillColor(NSColor.black.cgColor)
        ctx.fillEllipse(in: CGRect(x: -28, y: -62, width: 148, height: 148))
        ctx.setBlendMode(.normal)
    }
    ctx.restoreGState()
}

func render(foregroundOnly: Bool) -> NSBitmapImageRep {
    let rep = makeBitmap()
    NSGraphicsContext.saveGraphicsState()
    let ns = NSGraphicsContext(bitmapImageRep: rep)!
    NSGraphicsContext.current = ns
    let ctx = ns.cgContext
    ctx.clear(CGRect(x: 0, y: 0, width: size, height: size))
    if !foregroundOnly {
        drawBackground(ctx)
        drawBook(ctx, scale: 1.0, dy: 0)
        ctx.beginTransparencyLayer(auxiliaryInfo: nil)
        drawMoon(ctx, scale: 1.0, dy: 0, cut: nil)
        ctx.endTransparencyLayer()
    } else {
        // Adaptive foreground: keep the emblem inside the safe zone.
        drawBook(ctx, scale: 0.78, dy: -18)
        ctx.beginTransparencyLayer(auxiliaryInfo: nil)
        drawMoon(ctx, scale: 0.78, dy: -8, cut: nil)
        ctx.endTransparencyLayer()
    }
    NSGraphicsContext.restoreGraphicsState()
    return rep
}

try! FileManager.default.createDirectory(atPath: outDir, withIntermediateDirectories: true)
save(render(foregroundOnly: false), "ic_launcher_master.png")
save(render(foregroundOnly: true), "ic_launcher_foreground_master.png")
print("wrote icons to \(outDir)")
