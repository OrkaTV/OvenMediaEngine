---
title: Stop and Restart HLS Output
description: "Temporarily stop and later restart HLS or LL-HLS output without stopping the input stream or transcoder."
sidebar_position: 51
---

These APIs temporarily stop an HLS or LL-HLS publisher output while keeping the
input stream and transcoder running. Stopping flushes the current media and adds
`#EXT-X-ENDLIST`, so connected players finish normally. Media received while the
output is stopped is discarded.

Restarting removes `#EXT-X-ENDLIST` and resumes at a safe keyframe boundary with
an HLS discontinuity. This is different from `concludeHlsLive`, which is
permanent and cannot be restarted.

## Stop Output

```http
POST /v1/vhosts/{vhost}/apps/{app}/streams/{stream}:stopOutput
Authorization: Basic {credentials}
Content-Type: application/json

{
  "outputStreamName": "stream",
  "publisher": "llhls"
}
```

## Restart Output

```http
POST /v1/vhosts/{vhost}/apps/{app}/streams/{stream}:startOutput
Authorization: Basic {credentials}
Content-Type: application/json

{
  "outputStreamName": "stream",
  "publisher": "llhls"
}
```

`outputStreamName` is required. `publisher` may be `hls` or `llhls` and defaults
to `llhls`.

Both operations return `200 OK` when the transition succeeds. They return
`400 Bad Request` for invalid input, `404 Not Found` when the output or selected
publisher cannot be found, and `409 Conflict` when the output is already in the
requested state or was permanently concluded.
