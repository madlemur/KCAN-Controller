# kRPC capture fixtures

The JSON fixture file records framed kRPC messages as hexadecimal bytes. Capture
the complete payload, including the kRPC length prefix, from a known-good
session before replacing synthetic fixtures.

The fixture format is:

```json
{
  "version": 1,
  "fixtures": [
    {
      "name": "handshake",
      "kind": "client",
      "hex": "..."
    }
  ]
}
```

Required `kind` values are `client`, `server`, or `stream-update`. Capture at
least:

- connection handshake request and response;
- an `AddStream` request and response;
- a normal stream-update frame;
- a batch call and response.

Do not commit secrets or network credentials. Strip capture metadata and keep
only the protobuf/TCP payload needed to replay the message.
