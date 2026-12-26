// Foundation date arithmetic. DateComponents(calendar:timeZone:...) has 22 stack arguments past the registers.
import Foundation
func show(_ n: String, _ d: Date?) { print(n, d.map { "\($0.timeIntervalSinceReferenceDate)" } ?? "NIL") }
var c = DateComponents(); c.year = 2026; c.month = 12; c.day = 22
show("fresh", Calendar(identifier: .gregorian).date(from: c)); show("current", Calendar.current.date(from: c))
var u = Calendar(identifier: .gregorian); u.timeZone = TimeZone(secondsFromGMT: 0)!; show("utc", u.date(from: c))
show("ns", (u as NSCalendar).date(from: c)); show("byAdding", u.date(byAdding: .day, value: 3, to: Date(timeIntervalSinceReferenceDate: 0)))
show("byAddingC", u.date(byAdding: c, to: Date(timeIntervalSinceReferenceDate: 0)))
show("next", u.nextDate(after: Date(timeIntervalSinceReferenceDate: 0), matching: DateComponents(hour: 5), matchingPolicy: .nextTime))
show("bySet", u.date(bySettingHour: 5, minute: 6, second: 7, of: Date(timeIntervalSinceReferenceDate: 0)))
show("sod", u.startOfDay(for: Date(timeIntervalSinceReferenceDate: 5000)))
print("valid", c.isValidDate(in: u), c == DateComponents(year: 2026, month: 12, day: 22), c.hashValue == DateComponents(year: 2026, month: 12, day: 22).hashValue)
print("comps", u.dateComponents([.year, .month, .day], from: Date(timeIntervalSinceReferenceDate: 819590666)))
print("interval", u.dateInterval(of: .month, for: Date(timeIntervalSinceReferenceDate: 819590666)) as Any, u.range(of: .day, in: .month, for: Date(timeIntervalSinceReferenceDate: 819590666)) as Any)
