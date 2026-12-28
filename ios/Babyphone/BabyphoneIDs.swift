@preconcurrency import CoreBluetooth
import Foundation

/// Feste Kennungen, passend zu firmware/components/babyphone/babyphone.cpp
enum BabyphoneIDs {
    static let service = CBUUID(string: "7C3E0001-5B1A-4F0E-9A55-BA61F0E00001")
    static let command = CBUUID(string: "7C3E0002-5B1A-4F0E-9A55-BA61F0E00001")
    static let status = CBUUID(string: "7C3E0003-5B1A-4F0E-9A55-BA61F0E00001")
    static let networks = CBUUID(string: "7C3E0004-5B1A-4F0E-9A55-BA61F0E00001")
    static let live = CBUUID(string: "7C3E0010-5B1A-4F0E-9A55-BA61F0E00001")
    static let liveControl = CBUUID(string: "7C3E0011-5B1A-4F0E-9A55-BA61F0E00001")
    static let liveEvents = CBUUID(string: "7C3E0012-5B1A-4F0E-9A55-BA61F0E00001")
    static let liveAudio = CBUUID(string: "7C3E0013-5B1A-4F0E-9A55-BA61F0E00001")
    static let beacon = UUID(uuidString: "5C1F6B0E-3A54-4B7C-8F2D-BA61F0E0BEAC")!
    static let bonjourType = "_babyphone._tcp"
    static let port: UInt16 = 8080
}
