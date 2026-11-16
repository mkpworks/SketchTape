# Gumroad setup for SketchTape

## Products

Create two listings that download the **same** macOS installer:

1. **SketchTape Free** — $0, no license key
2. **SketchTape Pro** — one-time purchase, Gumroad-generated license keys

Gumroad does not provide an API for uploading product files. Publication is a manual dashboard step.

## App configuration

Copy `config/license-config.example.json` to:

`~/Library/Application Support/Sketch Tape/license-config.json`

Fill in:

- `gumroadProductId` — Pro product id from the Gumroad dashboard
- `freeProductUrl` / `proProductUrl` — public listing URLs
- `verifyEndpoint` — keep `https://api.gumroad.com/v2/licenses/verify`
- `supportUrl` — optional
- `updateManifestUrl` — optional HTTPS JSON update manifest

The app never embeds a Gumroad API access token. Verification posts `product_id`, `license_key`, and `increment_uses_count=false`.

## Activation

In the plug-in: **Settings → License**. Enter the Pro key and Activate. After a successful verification the edition becomes Pro and works offline. Revalidate checks again when online. Network failures are not treated as revocation.

## Checklist for each release

1. Upload the notarized installer to Free and Pro listings.
2. Confirm Pro license keys are enabled.
3. Confirm the product id in `license-config.json`.
4. Buy/test both listings.
5. Update release descriptions and version numbers.
