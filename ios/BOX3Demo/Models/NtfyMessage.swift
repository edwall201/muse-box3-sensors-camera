import Foundation

/// One line of ntfy's `/<topic>/json` stream.
struct NtfyEvent: Codable, Sendable, Equatable {
    enum Kind: String, Codable, Sendable {
        case open, keepalive, message
        case pollRequest = "poll_request"
        case other

        init(from decoder: Decoder) throws {
            let raw = try decoder.singleValueContainer().decode(String.self)
            self = Kind(rawValue: raw) ?? .other
        }
    }

    var id: String?
    var time: Int?
    var event: Kind
    var title: String?
    var message: String?
    var attachment: NtfyAttachment?

    init(id: String? = nil, time: Int? = nil, event: Kind, title: String? = nil,
         message: String? = nil, attachment: NtfyAttachment? = nil) {
        self.id = id
        self.time = time
        self.event = event
        self.title = title
        self.message = message
        self.attachment = attachment
    }

    init(from decoder: Decoder) throws {
        let c = try decoder.container(keyedBy: CodingKeys.self)
        id = try c.decodeIfPresent(String.self, forKey: .id)
        time = try c.decodeIfPresent(Int.self, forKey: .time)
        event = try c.decodeIfPresent(Kind.self, forKey: .event) ?? .other
        title = try c.decodeIfPresent(String.self, forKey: .title)
        message = try c.decodeIfPresent(String.self, forKey: .message)
        attachment = try? c.decodeIfPresent(NtfyAttachment.self, forKey: .attachment)
    }

    /// The event as a displayable message, or `nil` for open/keepalive lines.
    var asMessage: NtfyMessage? {
        guard event == .message, let id else { return nil }
        return NtfyMessage(
            id: id,
            date: Date(timeIntervalSince1970: TimeInterval(time ?? Int(Date().timeIntervalSince1970))),
            title: title,
            message: message ?? "",
            attachment: attachment
        )
    }

    static func decode(line: String) -> NtfyEvent? {
        let trimmed = line.trimmingCharacters(in: .whitespacesAndNewlines)
        guard !trimmed.isEmpty, let data = trimmed.data(using: .utf8) else { return nil }
        return try? JSONDecoder().decode(NtfyEvent.self, from: data)
    }
}

struct NtfyAttachment: Codable, Sendable, Equatable, Hashable {
    var name: String?
    var type: String?
    var url: URL?
    var expires: Int?

    var isImage: Bool { type?.hasPrefix("image/") ?? (name?.lowercased().hasSuffix(".jpg") ?? false) }
}

struct NtfyMessage: Sendable, Equatable, Identifiable, Hashable {
    var id: String
    var date: Date
    var title: String?
    var message: String
    var attachment: NtfyAttachment?
}
