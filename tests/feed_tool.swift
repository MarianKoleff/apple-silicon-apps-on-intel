// Makes a key, or signs a file as Sparkle's sign_update does.   feed_tool key FILE | feed_tool sign KEYFILE FILE
import CryptoKit
import Foundation
let a = CommandLine.arguments
if a[1] == "key" {
    let k = Curve25519.Signing.PrivateKey()
    try k.rawRepresentation.write(to: URL(fileURLWithPath: a[2]))
    print(k.publicKey.rawRepresentation.base64EncodedString())
} else {
    let k = try Curve25519.Signing.PrivateKey(rawRepresentation: Data(contentsOf: URL(fileURLWithPath: a[2])))
    print(try k.signature(for: Data(contentsOf: URL(fileURLWithPath: a[3]))).base64EncodedString())
}
