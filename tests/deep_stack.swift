// A program that calls itself through macOS without end, on a thread with a small stack. It has to stop, and say why: a
// thread without room cannot take a signal, so the note in crashes.log is written before the stack is used up.
import Foundation
@_optimize(none) func deep(_ n: Int) -> Int { [n, 1].sorted { a, b in deep(a + b) > b }.count }
let t = Thread { print(deep(1)) }
t.stackSize = 512 << 10
t.start()
sleep(20)
