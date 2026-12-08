# New York hero buildings: existing 3D scans (research, 2026-12-08)

Question: which New York landmark ("hero") buildings have 3D scans of the exterior or interior that could
be used to build kits, whole hero buildings or interiors in game?

Licence rule applied (`.claude/rules/modelling-assets.md`): CC0 or CC BY only; never NonCommercial,
Editorial, NoDerivs or unclear. Sketchfab facts were read from its public API (`/v3/models/<uid>`,
`/v3/search?downloadable=true`) on 2026-12-08; the rest are from the pages cited.

## Short answer

No famous Manhattan landmark has a scan we can use. Every high-quality scan of one is either private
survey data (restoration firms, NPS) or published NonCommercial (CyArk / Open Heritage 3D). The
downloadable "CC BY scans" of the Empire State, Chrysler, Flatiron and Rockefeller Center on Sketchfab
are almost certainly ripped from Google Earth: Google forbids that use, so their CC BY label is not valid.
Hero buildings still have to be modelled from references and kit pieces. What can be used is
street-level scans (ruined warehouse, Grand Central entrance, alley and subway surfaces) for texture and
detail sources, and open city data for massing.

## Landmark scans that exist but cannot be used

| Building | What exists | Why not usable |
|---|---|---|
| Statue of Liberty (exterior, interior, pedestal) | NPS HDP laser scans 2007 (Texas Tech) and 2019 ([NPS](https://www.nps.gov/articles/laser-scan-lady-liberty.htm)) | No public download |
| Ellis Island (Main Building, hospital) | Leica / NPS HDP scans, 60+ stations ([Leica](https://leica-geosystems.com/about-us/news-room/customer-magazine/reporter-75/the-reality-capture-of-ellis-island/the-reality-capture-of-ellis-island_3), [NPS](https://www.nps.gov/articles/000/habs-90th.htm)) | Viewer only, discontinued May 2025; no download |
| St. Patrick's Cathedral (facade, sanctuary, attic, cellar) | Restoration scans by [Langan](https://www.langan.com/portfolio/st-patricks-cathedral-restoration) and [East Coast Metrology](https://eastcoastmetrology.com/project-portfilio/st-patricks-cathedral-new-york/) | Private survey data; Sketchfab copy `034b7c36…` is Editorial, not downloadable |
| Cathedral of St. John the Divine | Columbia range scans, 2002 ([Columbia](https://www.cs.columbia.edu/~allen/STJOHN)) | Research data, no published dataset (would need to ask Peter Allen's lab) |
| Grand Central Terminal (concourse) | NavVis lidar run during the 2020 lockdown ([GeoWeek](https://www.geoweeknews.com/articles/haunting-3d-scans-capture-empty-new-york-landmarks/)); Sketchfab `9a13b1b6…` | Not published; Sketchfab copy is CC BY-NC-ND |
| New York State Pavilion, Queens (1964 World's Fair ruin) | CyArk/UCF/Langan terrestrial lidar, 38 GB ([Open Heritage 3D](https://doi.org/10.26301/3e9p-t207)) | CC BY-NC-SA |
| 394 West Broadway, Tribeca (boarded storefronts, 2020) | CyArk photogrammetry ([Open Heritage 3D](https://doi.org/10.26301/31hk-gj34)) | CC BY-NC-SA |
| NY Public Library (Bryant Park), Fulton St station, Brooklyn 15 St subway mezzanine, Bedford-Nostrand G stop | Phone lidar scans on Sketchfab (`d05932d0…`, `a5b57b33…`, `6827b1e3…`, `2ce101e6…`) | NonCommercial |
| Grand Army Plaza arch, Brooklyn | 3,500-photo + drone scan, 648k tris (`1ad149bf…`) | Editorial, not downloadable |
| Bannerman Castle, abandoned St. Paul's School (Long Island) | Large raw scans by spogna (`7ead86a6…`, `f500d1e5…`) | NonCommercial (and not NYC) |

If any of these matters enough (the NY State Pavilion is an obvious apocalypse hero), the route is to ask
the rights holder for a commercial licence: CyArk for Open Heritage data, the firm or NPS HDP for the rest.

## Downloadable "landmark scans" to avoid (Google Earth extractions)

`mohamedhussien` (Empire State `b925e7b3…` CC BY, `22b4f0f5…` BY-SA, `ab06ee05…` BY-ND; Chrysler
`6345ce92…`; Flatiron `11613264…`), `tarit.bs` Chrysler `2c2abb27…` (tagged `googleearth`),
`truekit` "New York City. Manhattan" `372bc495…`, `Vlad.Dumitru` Rockefeller Centre `11a2928e…` (5.4M
tris), `airstudios3d` "Lower Manhattan (Photoscan)" `aa296ae7…`. Signs: one baked texture over the whole
building, Wikipedia text as the description, 75k-300k triangles for a whole skyscraper. Google's Map
Tiles policies forbid extraction and offline use of Photorealistic 3D Tiles
([policies](https://developers.google.com/maps/documentation/tile/policies)), so the uploader could not
grant CC BY. They are also too coarse for a hero (metre-scale detail, smeared facades). At most, look at
them for massing, never ship them.

Hand-modelled CC BY landmark models (NanoRay: Chrysler `26be9287…`, MetLife `32d3a4a1…`, 40 Wall St
`f393883a…`, Central Park Tower `53c2458a…`; augustgamer1808 Woolworth `ca4d7aa3…`) are low-poly
(1k-40k tris), usable only as far-LOD silhouette references; they are not scans.

## Usable scans (CC BY, downloadable): detail and kit sources, not whole heroes

| Model | Author, licence | Size | Use |
|---|---|---|---|
| [Dilapidated Warehouse, Red Hook, Brooklyn](https://sketchfab.com/3d-models/2f9353289d5a47379ec4ecc77682c988) | brydaman, CC BY | 1.0M tris, DSLR photogrammetry | Best find: a whole ruined brick building. Hero lot for the waterfront, or source of weathered brick, cornice and window textures for the BrickTenement / CastIronLoft kits |
| [Grand Central station entrance](https://sketchfab.com/3d-models/4317825ca4794205a604df6579b6e605) | alban, CC BY | 524k tris, Tango phone scan | Reference and texture source for the 42nd St facade base; too rough to ship as geometry |
| [Freeman Alley dataset](https://sketchfab.com/3d-models/79e616eab10644f88cb772ddf71bfe0a) | matousekfoto, CC BY | 1.07M tris, 3x8k textures | Lower East Side alley: graffiti brick walls, fire escapes; also [Saulius.Zaura's version](https://sketchfab.com/3d-models/a1acde1460fd45d5bcf0deb12caccaa2). The source photos are the NYT R&D open dataset ([guide](https://rd.nytimes.com/projects/an-end-to-end-guide-to-photogrammetry-with-mobile-devices)) |
| [Day 37: snowed in Subway](https://sketchfab.com/3d-models/570d3f6cd74c4df9a9dad6c05c1f32d9) | alban, CC BY | 345k tris, phone lidar | Subway entrance stair and tile surfaces |
| [2nd Avenue Subway mosaic (86 St)](https://sketchfab.com/3d-models/5f28af46bb6b42de8a1045d92300f771) | guillermosainz, CC BY | 602k tris | Station wall section (artwork: keep it as reference, not a shipped texture) |
| [Room at the Ned NoMad](https://sketchfab.com/3d-models/6dbef46c8d3d43e4b34c1cab978cd8a1) | jtressle, CC BY | 518k tris, phone lidar | A real Manhattan hotel-room interior; layout and prop reference for the hotel floor kit |
| [Snowed building wall, Dumbo](https://sketchfab.com/3d-models/3fc15e985b8d463a89e1cc89d85cf658), [Fort Tryon Park tunnel](https://sketchfab.com/3d-models/578ee8f2fabf435a91500429ccc1a7fa) | Free Standard (Sketchfab licence) | 80k / 336k tris | Brick and stone surfaces; Standard licence allows use in a game but is not CC, so check it before use |
| [Brooklyn fire hydrant](https://sketchfab.com/3d-models/86948615886e44bfbf8478a583553350), [Brooklyn Ice Box](https://sketchfab.com/3d-models/c10b1fdb0f0e43e8bb92c5fb1c20bb1f) | artist88mcardle, CC BY | 446k / 100k tris | Street props |

Not New York, though labelled so: "Building - New York" (sweetmarni) is assembled from Megascans; "NYC Bank
Facade" is a Savannah film backlot set; "City NYC Buildings" is a keyword-stuffed upload. Skip them.

## Open city data (massing, not detail)

- NYC 3D Building Model (DCP, 2014 aerial survey, LOD2 roofs, every building, by community district):
  [download](https://www.nyc.gov/site/planning/data-maps/open-data/dwn-nyc-3d-model-download.page).
  Already listed in `city_notes.md` for landmark roof shapes; it gives each hero's exact footprint, setbacks
  and height.
- NYC 2017 topobathy lidar (classified LAZ, citywide, 180 GB; tiles from finder.nyc.gov):
  [data.gov](https://catalog.data.gov/dataset/topobathymetric-lidar-data-2017). Aerial, so roofs and
  setbacks, not facades.
- NYU 2019 Sunset Park aerial lidar + imagery, ~1 km2 of Brooklyn, very dense, **CC BY 4.0**:
  [NYU archive](https://archive.nyu.edu/handle/2451/60458). Only open dataset dense enough to show facade
  massing (cornices, bays); usable for the Brooklyn industrial waterfront.
- NPS HABS/HAER drawings (Library of Congress, public domain) for landmarks that have them: measured
  elevations and plans, the best free source for modelling a hero exterior and its interior layout to scale.

## Recommendation

1. Build heroes the way the kits work now: massing from the DCP 3D model, elevations from HABS drawings
   and Wikimedia Commons photos, facade detail from kit pieces; interiors from the Modular floor kits.
2. Bring in the Red Hook warehouse scan as the first scanned hero lot (CC BY, fits the apocalypse look),
   and use the Freeman Alley and subway scans as texture/detail sources.
3. For a true scanned landmark (NY State Pavilion first), request a commercial licence from CyArk; the
   data (38 GB lidar) exists.
