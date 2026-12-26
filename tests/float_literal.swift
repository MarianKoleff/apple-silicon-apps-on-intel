import Foundation
@inline(never) @_semantics("optimize.sil.specialize.generic.never") func half<T: BinaryFloatingPoint>(_ x: T) -> T { return x * 0.5 + 0.1 }
@inline(never) @_semantics("optimize.sil.specialize.generic.never") func lit<T: ExpressibleByFloatLiteral>(_ t: T.Type) -> T { return 2.75 }
struct Money: ExpressibleByFloatLiteral { var cents: Int; var tag = "m"; init(floatLiteral v: Double) { cents = Int(v * 100) } }
struct Raw: _ExpressibleByBuiltinFloatLiteral, ExpressibleByFloatLiteral { var d: Double; var note: String
  init(_builtinFloatLiteral v: _MaxBuiltinFloatType) { d = Double(_builtinFloatLiteral: v) * 10; note = "guest witness" }
  init(floatLiteral r: Raw) { self = r } }
print("double", half(3.0 as Double)); print("float", half(3.0 as Float)); print("cgfloat", half(CGFloat(3)))
print("lit", lit(Double.self), lit(Float.self), lit(CGFloat.self)); print("money", lit(Money.self)); print("raw", lit(Raw.self)); print("decimal", lit(Decimal.self))
var s = 0.0; for i in 0..<200000 { s += half(Double(i)) }; print("sum", s)
#if arch(arm64)
let h: Float16 = Float16(CommandLine.arguments.count) * 6.5
@inline(never) func w(_ x: Float16) -> (Int, Int) { (x.significandWidth, x.exponent) }
for v: Float16 in [h, 1, 0.1, 3, -1000, 65504, 6e-8, 6.1e-5, 0, .infinity, .nan] { let r = w(v); print("f16", v, r.0, r.1) }
#endif
#if arch(arm64)
@inline(never) func chk(_ n: Int) -> Int { var bad = 0; for b in 0..<65536 { let v = Float16(bitPattern: UInt16(b)); let d = Double(v); if v.exponent != d.exponent || v.significandWidth != d.significandWidth { bad += 1 } }; return bad }
print("all half values wrong:", chk(1))
#endif
