import Foundation
#if canImport(FoundationNetworking)
import FoundationNetworking
#endif

struct ConnectionTestResult: Sendable, Equatable {
    var ok: Bool
    var text: String
}

/// Failures from any of the three services, worded for the screen.
enum ServiceError: Error, Equatable, Sendable {
    /// A required setting is empty.
    case notConfigured(String)
    /// 401 from the BOX-3.
    case unauthorized
    /// 403 from the bridge.
    case wrongKey
    /// 404, e.g. an expired ntfy attachment.
    case notFound
    /// 503 from the BOX-3, with the text it sent.
    case unavailable(String)
    case http(status: Int, body: String)
    case transport(String)
    case decoding(String)

    var message: String {
        switch self {
        case .notConfigured(let what): "\(what) is not set. Open Settings to add it."
        case .unauthorized: "Wrong password (HTTP 401). Check the BOX-3 web password in Settings."
        case .wrongKey: "Wrong remote key (HTTP 403). Use the 4-digit key bridge.py printed."
        case .notFound: "Not found (HTTP 404)."
        case .unavailable(let text): text.isEmpty ? "The BOX-3 is busy (HTTP 503)." : text
        case .http(let status, let body):
            HTTP.describe(status: status) + (body.isEmpty ? "" : ": \(body)")
        case .transport(let text): text
        case .decoding(let text): "Unexpected reply: \(text)"
        }
    }

    /// Short form for status chips and test results.
    var short: String {
        switch self {
        case .unauthorized: "HTTP 401 Unauthorized"
        case .wrongKey: "HTTP 403 Forbidden"
        case .notFound: "HTTP 404 Not Found"
        case .unavailable: "HTTP 503 Service Unavailable"
        default: message
        }
    }

    static func from(_ error: Error) -> ServiceError {
        if let e = error as? ServiceError { return e }
        if let e = error as? URLError {
            return .transport("\(e.localizedDescription) (URLError \(e.code.rawValue))")
        }
        if error is DecodingError { return .decoding(String(describing: error)) }
        return .transport(error.localizedDescription)
    }
}

enum HTTP {
    /// Maps a non-2xx response to a `ServiceError`; returns normally for 2xx.
    static func check(_ response: URLResponse, body: Data) throws(ServiceError) {
        guard let http = response as? HTTPURLResponse else {
            throw .transport("Not an HTTP response")
        }
        let text = String(decoding: body.prefix(300), as: UTF8.self).trimmed
        switch http.statusCode {
        case 200..<300: return
        case 401: throw .unauthorized
        case 403: throw .wrongKey
        case 404: throw .notFound
        case 503: throw .unavailable(text)
        default: throw .http(status: http.statusCode, body: text.count < 120 ? text : "")
        }
    }

    static func basicAuth(user: String, password: String) -> String {
        "Basic " + Data("\(user):\(password)".utf8).base64EncodedString()
    }

    /// "HTTP 200 OK" for the Settings test buttons.
    static func describe(status: Int) -> String {
        "HTTP \(status) \(reason(status))"
    }

    private static func reason(_ status: Int) -> String {
        switch status {
        case 200: "OK"
        case 204: "No Content"
        case 400: "Bad Request"
        case 401: "Unauthorized"
        case 403: "Forbidden"
        case 404: "Not Found"
        case 405: "Method Not Allowed"
        case 408: "Request Timeout"
        case 429: "Too Many Requests"
        case 500: "Internal Server Error"
        case 502: "Bad Gateway"
        case 503: "Service Unavailable"
        case 504: "Gateway Timeout"
        default: HTTPURLResponse.localizedString(forStatusCode: status).capitalized
        }
    }
}
