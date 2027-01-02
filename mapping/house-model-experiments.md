# Experiments: house model iteration

*Single place to track experiments, conclusions, and open issues for the Stage 1 house 3D model. Map docs keep their own commentary; we log outcomes and next steps here.*

**Overall plan:** [plan-house-and-property-mapping](https://github.com/symmatree/fables/blob/main/Datasets/plan-house-and-property-mapping.md)

### Levels of success

1. **Build one good map once.** A house model with correct geometry, clean textures (no twig projection), visible eaves/overhangs, plus a good heightfield for the yard and (eventually) woods with fallen logs visible in the point cloud. **Not yet achieved.** 02-16 had twig textures on all walls and no eave coverage (all high-altitude, nothing in shadow). House-2 is "basically usable" but has ~2 m corner error on the north wall and twig projection there.
   - **What usable means (Seth, 2026-12-14):** set empirically over time by using the map -- evaluating drainage,
     planning landscaping, a prior and context for land navigation and rover image collection, a base for
     extending the map overhead and under the canopy, rendering for Home Assistant and security views, precision
     enough to show change (trees falling, substantial earth moving), and eventually a prior for localization.
     Not a list of failure modes enumerated in advance.
   - **Current baseline geography (2026-11-15): the `-prune-min40` connected core.** 270 of house-2's 446 images, with the grid and close orbit concentrated on the house. It was built once, by hand, with manual image selection and other tradeoffs, so it does not show the process is repeatable. What it has is consistent: camera centres against GPS, the house walls straight and square, and brick and windows in the dense cloud lining up with the photos. It is sparse rather than wrong: 78 images not placed, 81 only in GPS-placed partials, and the NNE wall thin in the dense cloud. The gaps are to be filled by fixed-position fits against it (Anchored localization of hard frames).
   - **Where it is:** `mapping-sim/baselines/bond-2026-02-21-house-2-min40-core/` on the datasets share. Its README gives the build from house-2's images, step by step, with the scripts, the 270-shot list (`core-shots.json`), the submitted workflows, and checks that the scripts reproduce the runs. The runs are `mapping-sim/runs/bond-2026-02-21-house-2-odm362-prune-min40` and `...-prune-min40-core` (the core alone, densified).
2. **Build an acceptable map almost every time under controlled conditions.** An understood, predictable process where we can robustly predict success and choose to avoid known failure conditions (weather, lighting, focus settings). Requires understanding which variables matter and what their safe ranges are.
3. **Build an acceptable map in almost any conditions.** Leverage understanding of failure modes to *mitigate* rather than merely *avoid* them. The "snowglobe" use case is the aspirational target: reconstruct from underexposed, high-dynamic-range, low-texture evening images in snow. Strategy: align difficult images to an existing (good) bundle adjustment without updating the geometry; possibly preprocess images for feature visibility during reconstruction but use original moody imagery for texturing and point-cloud coloring.
4. **(Separate axis) Maintain a map over time.** Stable point cloud and texture that update to reflect real changes (renovations, seasonal shifts, drainage work) without random jitter or convergence failures across recaptures. Underpins the broader rough-and-ready BIM and smart-home management goals. May require strong priors from previous captures and accumulated confidence.

Current status: working toward Level 1. Most analysis has been diagnostic (understanding *why* it fails). Only 2 full collection runs to date (02-16 snow + grid/orbit; 02-21 grid/orbit + close-orbit), of which only the second included close-orbit imagery.

> **Tentative: reading this doc through the "operating-envelope" lens (2026-07-28).** A framing being tried on the coordinator ledgers (`analysis/operating-envelopes.md`, `vio-quality-experiments.md`) may fit here too -- and the **Levels of success above already are it**: Level 2 is *"understand which variables matter and their **safe ranges**"* (characterize the envelope), Level 3 is *"**mitigate** rather than merely **avoid**"* (expand it). The lens: state each finding as a claim about **an observable metric**, the **region of driver-space** that governs it, and the **decision** it informs. It sorts cleanly, and where a finding **resists** the form, the resistance is the signal:
> - **Boundary sweet-spot** (Conclusion 1) -- *fits, a positive window:* metric = reconstruction quality (shots reconstructed, GPS ce90, displacement) ; region = boundary size (tight `house` < optimal `house-2` ~84x84 m > wide `uncrop` ~180 m) ; decision = set the boundary. This is exactly a **nailed positive window** with a safe range.
> - **Barometric drift** -- *fits:* metric = altitude error/drift ; region = sensor thermal state x ambient delta T x weather trend ; decision = the equilibration protocol (power on outdoors, wait 3-5 min). A safe-range claim.
> - **Twig texture projection** -- *resists (region ill-defined):* the mechanism is partly understood but the *governing driver axis* isn't identified, so there's no region to bound yet -> the gap is **needs a discriminating probe**, not a metric.
> - **Frozen-skeleton localization / geometric priors** -- *resists (category mismatch):* these are **solution proposals** ("build this"), not envelope claims -- they have no metricxregionxdecision because they're answers, not boundaries. Keep them as proposed *mechanisms*, not forced into claim form.
>
> Not every finding can or should be pinned now (Level-1-stage, only 2 runs) -- but naming *which kind of gap* each has (needs-probe / ill-defined-region / it's-a-solution-not-a-claim) is itself the value. Tentative; adopt or discard.

---

## Experiments log

One row per run. Fill in blanks from map docs and memory; question marks where we don't yet have a single source of truth.

| Map | Input imagesets | Collection (alt, overlap, speed, pattern, gimbal) | ODM (boundary, feature/pc quality, 3d mesh) | Outcome / usability note |
|-----|-----------------|---------------------------------------------------|---------------------------------------------|--------------------------|
| [odm-maps-bond_ave-2026-02-16](https://github.com/symmatree/fables/blob/main/Datasets/odm-maps-bond_ave-2026-02-16/odm-maps-bond_ave-2026-02-16.md) | [imagesets-bond_ave-2026-02-16-grid](https://github.com/symmatree/fables/blob/main/Datasets/imagesets-bond_ave-2026-02-16-grid.md), [imagesets-bond_ave-2026-02-16-orbit](https://github.com/symmatree/fables/blob/main/Datasets/imagesets-bond_ave-2026-02-16-orbit.md) | 25 m alt; grid 75/70% overlap, 20 km/h, -70 deg; orbit 10 km/h, 36.6 m radius. GSD 1.1 cm | Defaults (not recorded in map doc) | Not usable: tree textures projected on all sides, gaps under eaves, model gaps in point cloud; garage door mush; slight gutter waviness. DEM good for downed logs |
| [odm-maps-bond_ave-2026-02-21-house](https://github.com/symmatree/fables/blob/main/Datasets/odm-maps-bond_ave-2026-02-21-house/odm-maps-bond_ave-2026-02-21-house.md) | [imagesets-bond_ave-2026-02-21-grid](https://github.com/symmatree/fables/blob/main/Datasets/imagesets-bond_ave-2026-02-21-grid.md), [imagesets-bond_ave-2026-02-21-orbit](https://github.com/symmatree/fables/blob/main/Datasets/imagesets-bond_ave-2026-02-21-orbit.md), [imagesets-bond_ave-2026-02-21-house-close-orbit](https://github.com/symmatree/fables/blob/main/Datasets/imagesets-bond_ave-2026-02-21-house-close-orbit.md) | Same plan as 02-16 (25 m, 20/10 km/h). Close-orbit: manual waypoints within tree line, 5 km/h. See [imagesets-bond_ave-2026-02-21-flight](https://github.com/symmatree/fables/blob/main/Datasets/imagesets-bond_ave-2026-02-21-flight.md). GSD 1.0 cm | Tight crop; feature-quality ultra, pc-quality high, use-3dmesh true | Tight cutline -> degenerate spa geometry; north wall insane + twigs projected; camera positions poor on north side |
| [odm-maps-bond_ave-2026-02-21-house-2](https://github.com/symmatree/fables/blob/main/Datasets/odm-maps-bond_ave-2026-02-21-house-2/odm-maps-bond_ave-2026-02-21-house-2.md) | Same as house | Same | Looser lasso + min_num_features: 30000 (vs default 10000 in house); bad camera poses still outside this boundary | **Best result so far.** Basically usable except north wall: corner ~2m off, twigs projected on texture. Orthophoto a little soupy, waviness near water feature. 3x more features -> 2.6x more points, 21 more shots reconstructed (400 vs 379) |
| [odm-maps-bond_ave-2026-02-21-uncrop](https://github.com/symmatree/fables/tree/main/Datasets/odm-maps-bond_ave-2026-02-21-uncrop) | Same as house | Same | auto_boundary: true (no manual boundary); min_num_features: 30000; dem_gapfill_steps: 0; dtm: false. Otherwise same as house-2 | **Worse than house-2 on every metric.** 392/446 shots (vs 400), GPS ce90 2.43 (vs 1.57), track length 3.35. Auto-boundary was 4x larger than house-2 but reconstructed less area (13947 vs 14959 m2). Many images well-placed in house-2 had 14-38 m displacements in uncrop. Wider boundary introduced noise, not stability. |
| `bond-2026-02-21-house-2-odm362` (cluster, `mapping-sim/runs/` on the datasets share) | Same as house | Same | house-2's options on ODM 3.6.2 (house-2 was 3.5.6), via the tiles `mapping-sim-imageset` workflow; `opensfm/` kept | 394/446 shots; median horizontal displacement 1.42 m (house-2: 0.85 m); GPS avg error 3.04 m. Grid DJI_0010-0019 placed 17-44 m and 35-73 deg off, as a group, resected last with 11-32 inliers; the grid east of E 40 m bent down (median dz -3.2 m). See Reconstruction quality. |
| `bond-2026-02-21-house-2-odm362-prune0009-0020` | The above minus grid DJI_0009-0020 (434 images) | Same | Same | 381/434 shots; median / p90 horizontal displacement 0.59 / 1.04 m; GPS avg error 1.11 m; east-side bend gone. New outliers 7-25 m off, all placed with 10-39 inliers: DJI_0819-0821, 0841, 0859, 0939, 0990, 0008. |
| `bond-2026-02-21-house-2-odm362-prune-min40` | Same 434, with every match to close-orbit DJI_0635/0636 removed | Same | Features and matches reused from the run above; `resection_min_inliers: 40` in `opensfm/config.yaml` | 351/434 shots; median / p90 horizontal displacement 0.44 / 0.80 m, none over 7 m; GPS avg error 0.56 m. The connected model is 270 shots (164 grid, 64 close orbit, 42 orbit); the other 81 are in 21 partial reconstructions of 2-29 shots that ODM merged in by GPS, mostly the grid east of E 35 m. Argo `mapping-sim-imageset-744mb`. |
| `bond-2026-02-21-house-2-odm362-prune-min40-core` | Same 434 globs; reconstruction limited to `-prune-min40`'s 270-shot connected model | Same | Seeded with `-prune-min40`'s pre-geo-export reconstruction, keeping the 270 core shots and the 486,478 sparse points no other shot observes; ODM redoes undistortion, densification and everything after. Build: `mapping-sim/baselines/bond-2026-02-21-house-2-min40-core/` | The baseline geography, densified from the core alone. 36.4M points after filtering (min40: 34.3M). At 1-4 m above its DTM it gives the same house outline as min40's cloud; the band of points east of the house in min40's slice is not there. Points within 25 cm of each main wall plane, 25th-75th percentile spread: SSW 1.5 cm, WNW 3.7 cm, ESE 9.0 cm, NNE 14.5 cm; the NNE face fills 8% of 1.5 cm cells, the others 20-34%. OpenMVS 1,329 s. Argo `mapping-sim-min40-core-cfpbm`. |
| `...-prune-min40-core-mesh8m` | `-prune-min40-core`'s dense cloud | Same | Seeded from `-prune-min40-core` through `odm_filterpoints` (`build/seed_mesh.sh`); `--mesh-size 8000000 --mesh-octree-depth 12` (core: 2,000,000, 12); `--end-with mvs_texturing` | Mesh 15,660,782 faces, meshing 520 s. ODM OOM-killed at the 56Gi limit after `odm_mesh.ply` was written; `odm_texturing/` holds only the conf and an empty `tmp/`. Argo `mapping-sim-min40-core-mesh8m-z8v87`. |
| `...-prune-min40-core-mesh16m` | Same | Same | As mesh8m with `--mesh-size 16000000` | Mesh 31,504,715 faces (the Poisson output undecimated), meshing 510 s. OOM-killed the same way. Argo `mapping-sim-min40-core-mesh16m-v99kn`. |
| `...-prune-min40-core-d13` | Same | Same | As mesh8m with `--mesh-size 100000000 --mesh-octree-depth 13` | Mesh 171,300,480 faces, meshing 1,997 s. OOM-killed the same way. Argo `mapping-sim-min40-core-d13-s5svw`. |
| `...-prune-min40-core-ultra-tiles` | `-prune-min40-core`'s seven OpenMVS sub-scenes | Same | OpenMVS `DensifyPointCloud --resolution-level 1` (core: 2) on each `scene_000N.mvs`, one tile at a time, then `--filter-point-cloud -20`; no merge, no meshing (`build/ultra-tiles-wf.yaml`) | 177.6M filtered points over the seven tiles against 47.4M for the core's tiles. See Dense cloud and mesh resolution. Argo `mapping-sim-ultra-tiles-g2cpp`. |
| `flight-2026-12-13-map-attempt-2` (map attempt 2) | campod stills of 2026-12-13-map-attempt-2: ne, nw, se, sw, 361 each (airborne, body rate under 10 deg/s and speed under 4 m/s through the readout: `inputs/stills/2026-12-13-map-attempt-2-rate-under-10.txt`) | `ardupilot/map-test.waypoints` in Auto: six lines 22-26 m apart along 23 deg, 30 m, 3 m/s; RTK float until 361.7 s FC, about 90 s into the lines; EKF height from GPS (coordinator#949) | the settled settings, 217 x 190 m boundary (`inputs/boundaries/`), vehicle masks (`inputs/masks/2026-12-13-map-attempt-2/`), through `odm_report` | Pending. The first flight with sharp imagery from all four pods over a planned survey (lens caps off; median sharpness 2.40-2.65 per pod). The turns are left out (they reach 61 deg/s). First looked at for physical plausibility -- no vertical jumps, no walls of twigs, no impossible manifolds, no walkway in several partial copies -- then measured against the ground control flags, by a ground GPS and then the total station. |

*Mission params: 02-21 grid/orbit used the same DroneLink plan as 02-16. Key collection differences were autofocus change mid-flight and camera settings; see [imagesets-bond_ave-2026-02-21-flight](https://github.com/symmatree/fables/blob/main/Datasets/imagesets-bond_ave-2026-02-21-flight.md). We still want structured mission params from DroneLink recorded locally (tiles#343).*

*Ground conditions: 02-16 had snow cover (initially feared featureless, but matched 379/380). By 02-21 a sharp thaw left bare leaf-litter. Despite similar dates and solar angle (~39 deg at noon), ground conditions were very different. Snow likely helped matching significantly -- see Learnings for analysis.*

*Gimbal warnings: DroneLink frequently warned about "gimbal movement limits" during turnarounds in the crosshatch grid. Likely caused by commanding sharp direction changes that exceed the gimbal's stabilization range. See turnaround fragility analysis in Learnings.*

*Focus test (late Feb 2026): Attempted static focus at 25 m AGL. Sharpest point was roughly 2/3 through the focus range, NOT at infinity. Previous analysis suggested hyperfocal distance was close enough to use infinity, but this was wrong operationally. Focus was set by eyeballing the live feed, which is not repeatable. Need better tooling: focus peaking in DroneLink UI, magnification, or some other aid for consistent focus setting.*

*Shutter speed test (late Feb 2026): Attempted flight on an overcast/foggy day (nice diffuse lighting, but dark). Test shots had significant motion blur. Set manual shutter to ~1/400. Need to think carefully about minimum shutter speed given flight speed, GSD, and acceptable blur budget.*

*Tree collision (late Feb 2026, same session as focus/shutter tests): On the first grid mission attempt, the drone stopped near the first turnaround -- very close to a treetop. Manually raised height and returned to origin, assuming the grid plan routed around a tall tree. Set manual focus, adjusted shutter, relaunched. Completed roughly one grid line, then flew directly into a tree. Damage: at least two shattered prop blades, possibly more need replacement. Conditions: ~40 F / 4 C, overcast/foggy, launched quickly from warm indoors (routine is fast now). Within a couple of minutes of collecting debris and going inside, heavy rain started. See new open issue "Barometric altitude drift" for root cause analysis. **Post-crash action items:** replace damaged blades (need to buy spares); check camera calibration on next flight; consider a short targeted mission (e.g. close-orbit only) as first post-crash flight to verify camera/gimbal health before committing to a full grid.*

---

## Conclusions

Higher-level truths distilled from the experiments so far.

1. **Tighter boundaries can produce better reconstruction than wider ones.** ODM's `auto_boundary` derives a boundary from point cloud density, not camera positions -- for this scene it produced a ~180x180 m extent covering the entire flight area, roughly 4x the bounding box of the manual house-2 boundary (~84x84 m). The wider boundary performed worse on every metric: fewer reconstructed shots, worse GPS accuracy, and previously well-anchored images destabilized with 14-38 m displacements. The manual house-2 boundary appears near-optimal for this scene -- wide enough to include useful context around the house, narrow enough to exclude distant trees and terrain that introduce matching noise. "Include everything" is not a safe default; boundary tuning matters.
   - **Caveat (2026-12-13): an unrecorded variable, or a wide spread between identical runs.** In ODM 3.5.6
     (the version these runs used) and 3.6.2, `--boundary` and `--auto-boundary` act only from
     `odm_filterpoints` on: `opendm/config.py` maps both to that stage, and only it reads them; they crop
     the dense cloud, then the DEM and orthophoto. Each run's `task_output.txt` (`odm-maps/bond_ave-2026-02-21-*`)
     shows the same: the boundary first appears at FPCFilter, after OpenSfM. Between house-2 and uncrop,
     OpenSfM's input was the same -- the same 446 images and positions (`images.json`), every OpenSfM
     option equal (`log.json`; they differ in boundary, `crop`, DTM and `dem_gapfill_steps`) -- yet
     OpenSfM's results differ: 400 against 392 shots, CE90 1.57 against 2.43 m, and the displacements
     above. So either something not recorded changed the solve (uncrop ran on a different, 47 GB machine;
     Conclusion 2) or identical runs spread this widely. The measurements stand; what the boundary did to
     the reconstruction, as distinct from the dense cloud and the products, is open. House against
     house-2 changed `min_num_features` (10000 to 30000) as well as the boundary, and of the two only
     the features reach OpenSfM.

2. **Ultra-quality features and high-quality point cloud are feasible at this dataset size.** With ~446 input images at 1 cm GSD, `feature-quality: ultra` + `pc-quality: high` + `min_num_features: 30000` + `use-3dmesh: true` completes in 50-70 minutes on 32 cores with 32 GB RAM (house, house-2). The uncrop run used a 47 GB system but the same settings completed on 32 GB for the boundary-constrained runs. There is no reason to use lower quality settings for datasets of this scale.

3. **Per-shot GPS displacement and dropped-image maps are the most informative diagnostics.** Raw aggregate stats (GPS ce90, reprojection error) can be misleading -- house-2 has the best visual result but worse ce90 than house. Plotting each shot's displacement from its original GPS position immediately reveals which images are pulling the model (up to 20+ m off) and where the reconstruction is unstable. Dropped-image maps show spatial clustering (NW edge, over the problem north wall) that aggregate drop counts hide. Both are generated by `polisher/facts/analyze_odm_reconstruction.py`.

4. **Autofocus on treetops is a systematic problem for photogrammetry in wooded scenes.** Autofocus picks the highest-frequency signal (twigs at canopy level), leaving ground features -- which are more useful for matching -- slightly soft. This compounds with bare leaf-litter (low-contrast ground) and directional winter lighting to produce poor matching in tree-dominated areas. Static focus set to ground distance (~flight AGL) would be the single biggest collection improvement.

5. **Snow cover and diffuse lighting dramatically improve matching in wooded areas.** 02-16 (snow + overcast) matched 379/380 in exactly the same terrain where 02-21 (bare ground + direct sun) struggles. The trees are identical between collections; the difference is ground texture and lighting. Snow provides high-contrast features that remain matchable even when slightly defocused; diffuse lighting eliminates shadow-boundary parallax. These are the dominant variables, not flight speed or overlap.

6. **Three distinct failure modes by area, each with different root causes.** SE = displacement (terrain drops 15-26 m, doubling AGL and worsening focus/GSD; low-texture ground). NW = drops (flight perimeter + turnaround gimbal instability; terrain is flat). NE/north wall = drops + high-displacement survivors on level ground with normal AGL (autofocus + poorly anchored images pulling geometry). Processing parameter changes alone cannot fix SE or NW; the north wall is the most promising target for reprocessing with image exclusion.

7. **ODM's "area" statistic is reconstructed camera footprint, not boundary or orthophoto area.** The `processing_statistics.area` field in `stats.json` measures the ground area covered by successfully reconstructed cameras. This is why uncrop (13947 m2) < house-2 (14959 m2) despite uncrop's boundary being 4x larger: uncrop reconstructed fewer cameras and covered less ground. Do not use this metric to compare boundary sizes -- compare the actual boundary geometries or orthophoto extents instead.

---

## Open issues

Each topic tracks confirmed findings, current theories, disproven ideas, and next steps. A topic closes when confirmed theories fully explain the observed behavior.

### North wall geometry (corner ~2 m off)

**Confirmed:**

- **Autofocus locks onto treetops, not ground.** Spot-check of NE/north-wall images confirms focus is consistently on the tops of trees (twigs = highest-frequency signal in frame) rather than the ground. Ground features -- including human-made structures visible in orbit and some grid images -- are slightly soft. One orbit image (DJI_0044 area) also shows possible extra blur in the top-right corner, possibly contamination on the lens. Autofocus changed mid-flight (tap-to-focus, manually picked spots). Confirmed across SE, NW, and NE images from both grid and orbit.
- **High-displacement survivors are net-negative and likely pulling the corner.** DJI_0820/0821 were dropped in house but recovered in house-2 with 14-18 m displacements, landing right near the north wall. Uncrop made them worse (22-26 m). The mechanism is understood: low `resection_min_inliers` (10) lets poorly anchored images through. Interventional tests on ODM 3.6.2: excluding one bad group (`-prune0009-0020`) cut median displacement from 1.42 to 0.59 m, but 0819-0821 came back 19-22 m off with 13-18 inliers; at 40 inliers (`-prune-min40`) none is over 7 m off, but the east grid and close-orbit 0629-0634 fall out of the main model into GPS-placed pieces. The corner itself has not been measured in either run.

**Current theories:**

- **The north wall problem is fundamentally occlusion, not just degradation.** Unlike the SE corner (where trees are *above* the ground target and degrade features through parallax/focus), the north side has trees *between* the camera and the house wall. The wall is physically obstructed from grid images, not just defocused. Static focus and higher altitude would help the SE (sharper ground features, less parallax) but would NOT help the north wall because the physical obstruction remains. This means the north wall specifically needs either: (a) close-orbit imagery from below the canopy winning over bad grid images in reconstruction, or (b) excluding grid images with canopy contamination from the north-wall area, or (c) the frozen-skeleton approach where the wall geometry is constrained by a prior.
- **Close-orbit autofocus behavior is unclear and may not be helping.** The close-orbit is within the tree line, pointed at the house, so autofocus *should* lock onto the house wall (largest, nearest high-contrast target). But DJI/DroneLink autofocus behavior is not well understood -- it's unclear whether it fires once at mission start, continuously, on each waypoint, or some other pattern. If AF locks onto a nearby trunk or branch rather than the house behind it, the close-orbit images would also have degraded wall features. The DJI_0044 blur observation is consistent with this. Spot-checking close-orbit focus specifically (not just grid images) would clarify.
- **Nearfield parallax (cross-ref Reconstruction quality).** If the nearfield parallax theory is correct, the north wall grid images are built on unstable twig features at canopy height rather than ground/structure features. The north side has dense tree cover between camera and wall, making this worse than other sides. Higher altitude or DEM-guided feature masking might improve north-wall geometry even without new close-orbit images.

**Weakened:**

- ~~Insufficient close-orbit coverage on the north side specifically.~~ Originally theorized that manual waypoints within the tree line might have uneven coverage. However, evidence increasingly points to bad grid images (high-displacement survivors) overriding good close-orbit data, not missing close-orbit images. Close-orbit images are NOT dropped in any run. The problem may be that ODM uses the badly-placed grid cameras for the north wall geometry because they pass the lenient resection threshold. Not fully disproven but weakened as the primary explanation.

**Disproven:**

- ~~Wider boundary / include all camera positions~~ -- tested by uncrop (auto_boundary, 179x182 m extent, 4x house-2). Result: worse on every metric. The north wall problem is not caused by boundary exclusion.
- ~~No technical image faults~~ -- spot-check of SE and NE images reveals autofocus is consistently on treetops rather than ground, making ground features soft. This IS a technical fault, just a systematic one (autofocus behavior) rather than per-image.

**Next steps:**

- [x] **(b) Spot-check** problem images for focus/blur/exposure. **Done.** Focus is consistently on treetops, not ground. Ground features are soft. One possible lens contamination. See Learnings for details.
- [ ] **(e/g) Reprocess** with house-2 boundary but exclude known high-displacement images (DJI_0820, DJI_0821, DJI_0841, DJI_0902, etc.), or raise `resection_min_inliers` to 50-100 to auto-reject poorly anchored images. Tests whether removing noisy cameras fixes the corner.
- [ ] **Future flight: set focus statically to ground distance** rather than autofocus. Autofocus picks the highest-frequency signal (twigs at treetop level), leaving the more useful ground features soft. Manual focus at flight altitude (~25 m AGL) would sharpen ground while only slightly softening treetops. Investigate DJI/DroneLink focus lock options.
- [ ] **Spot-check close-orbit images for focus target.** Grid image autofocus is confirmed as locking onto treetops, but close-orbit images (within tree line, pointed at house) have not been specifically checked. If AF fires continuously and locks onto a nearby trunk or branch rather than the house wall, close-orbit images would also have degraded wall features. DJI/DroneLink AF behavior (one-time vs continuous vs per-waypoint) is not well documented. Check a few close-orbit images to see where focus actually landed.
- [ ] **SketchUp shape prior (cross-ref Reconstruction quality).** A rough extrusion model of the house used as a soft bundle adjustment constraint could directly prevent the ~2 m corner displacement by penalizing gross wall curvature. Would not require better input images -- purely a processing improvement on existing data.

### Twig texture projection onto walls

**Confirmed:**

- Tree texture projection is a **texturing** issue, not point classification. The geometry/point cloud is correct; ODM's texture selection picks pixels where twigs are between camera and wall surface.
- Close-orbit images (captured within tree line) improved texture on most sides vs 02-16, which had twigs on **all** sides. But the north wall is still affected.

**Current theories:**

- **`texturing-data-term: gmi` prefers twigs over walls.** ODM defaults to gradient magnitude image, which scores high-contrast twig-against-wall pixels highly. Switching to `area` (prefer larger continuous patches) should deprioritize twig pixels.
- **Close-orbit images not selected as texture source for the north wall.** The close-orbit images exist but ODM may prefer grid images (shot through branches) due to view-angle weighting or other texture selection parameters.
- **Auto-exposure variation causing soupy orthophoto.** Sunny white balance + auto exposure in strong directional winter light could produce exposure jumps between passes. Worth checking if the orthophoto "soupiness" in house-2 correlates with pass boundaries.

**Disproven:**

(none yet -- no texturing experiments run)

**Next steps:**

- [ ] **(c) texturing-data-term: area** run. House-2 boundary + same settings, single change vs house-2. Not exposed in WebODM UI; requires CLI or config edit.
- [ ] Investigate whether ODM's texture selection output reveals which source images are used per mesh face.

### Reconstruction quality (drops, displacement, stability)

**Confirmed:**

- **High-displacement survivors are net-negative.** Strongly confirmed by uncrop: images well-placed in house-2 (DJI_0901: 0.3 m, DJI_0862: 0.5 m) exploded to 24-38 m displacements. Low `resection_min_inliers` (10) lets poorly anchored images through. Uncrop had 209 shots >1 m vs 158 in house-2, 75 in house, 54 in 02-16.
- **Boundary affects which images drop and where, but is not the sole driver.** Uncrop dropped more (54) than house-2 (46) despite no boundary. The wider context likely introduces ambiguous matches.
- **Dropped-image and GPS displacement maps are the most revealing diagnostics** (see Conclusion 3). Generated by `polisher/facts/analyze_odm_reconstruction.py`; see `reconstruction_status.png` and `dropped-images.md` in each map doc.

**Current theories:**

- **`min_num_features: 30000` is an independent improvement** over the default 10000, but confounded with boundary change in house-2 (563k initial points vs 214k, 21 more shots reconstructed). Would need a run with house-tight boundary + 30000 to isolate. See also the "mixed blessing" theory below about the interaction with lenient filtering.
  - **On synthetic stills (2026-12-21 to 30):** with nothing else changed, camera errors, the cloud and the focal length improved at every step from 10,000 to 17,000, 30,000 and 40,000 features kept, with diminishing returns; at the same count, full-size and half-size images agreed, but a half-size image runs out at about 17,000 ([sim/experiments.md](sim/experiments.md), topic 9). The render has no noise, blur or canopy, so it says nothing about the canopy-matching concern below.
- **Boundary size has a "sweet spot."** Confirmed by three runs: tight (house) < optimal (house-2, ~84x84 m) > wide (uncrop, auto, ~180x180 m). See Conclusion 1. Too tight clips useful context; too wide introduces noise.
- **Turnaround images are fragile, especially in NW.** Row endpoint images drop at 31% vs 7.7% mid-segment in house-2. NW turnarounds are worst (67% dropped). DroneLink warned about gimbal movement limits during sharp turns, which may cause motion blur or frame instability at row endpoints. However, SE turnarounds only drop at 10% -- SE's problem is displacement (28% of mid-segment images >2m), not drops. Filtering turnarounds alone would not fix SE but might help NW.
- **SE corner is low-matchability due to three compounding factors.** (1) Autofocus locks onto treetops, leaving ground features soft; (2) bare leaf-litter ground is low-contrast even when in focus; (3) strong directional lighting creates intra-pass parallax issues. 02-16 (snow + diffuse light) matched 379/380 in the same area because snow provides high-contrast ground features that remain matchable even when slightly defocused. Static focus at ground distance + snow/overcast conditions would likely fix the SE corner entirely. Both crosshatch passes are equally affected, confirming this is spatial, not flight-direction or camera related.
- **Intentional slow shutter speed could selectively blur nearfield features.** If nearfield parallax is the problem, an intentionally slow shutter would cause more motion blur for close objects (which have greater apparent velocity) than for the ground (further away, less apparent motion). This would optically suppress the twigs' feature attractiveness while keeping ground features relatively sharp. The tradeoff is overall image quality degradation; the shutter speed would need to be tuned to blur objects at canopy distance (~10 m) while keeping ground (~25 m) acceptably sharp. At 20 km/h (~5.6 m/s) and 1 cm GSD, ground-level blur at 1/100 s would be ~6 pixels while canopy-level blur would be ~14 pixels. **Highly speculative** -- needs careful calculation and likely a test flight before committing.
- **DEM-guided feature selection could filter out canopy features before matching.** Using a publicly available mapping DEM (e.g. USGS 3DEP, state lidar) as a prior for ground elevation, features could be reprojected to approximate 3D positions and those significantly above ground level downweighted or excluded before the matching stage. This would force the matcher to use ground-level and structure-level features, avoiding the nearfield parallax problem entirely. Features selected this way would also be more likely to persist across collection days (ground and structures vs. ephemeral twigs). Implementation could range from a pre-processing mask (easier: generate a "canopy probability" mask per image using the DEM + camera pose, suppress features in high-canopy zones) to a modification of OpenSfM's feature selection (harder: fork required). **Untested concept** -- feasibility depends on DEM resolution vs. canopy variability.
- **Nearfield parallax may be the dominant matching problem in wooded scenes (unifying theory).** At 25 m AGL with ~15 m trees, treetops are ~10 m from the camera while the ground is 25 m away. Parallax (apparent motion between adjacent frames) scales as 1/distance, so treetop features have ~2.5x the parallax of ground features. This creates several compounding problems: (a) feature matching must account for much larger pixel displacements for nearfield objects; (b) twigs at varying canopy heights form a "parallax soup" with no coherent depth plane; (c) wind moves twigs between shots (even 2 s apart), adding noise to nearfield features; (d) nearfield features don't persist across collection days (growth, breakage, wind position). If true, this theory predicts: higher altitude reduces the parallax ratio and may push twigs below feature-detection resolution; higher overlap reduces absolute parallax for all objects; and the 02-16 snow success may partly be because wet, poorly-lit twigs were weak features while high-contrast snow dominated matching. **Testable** -- see feature-height analysis and altitude/overlap experiments in Next steps.
- **Track length filtering may naturally reject twig features (cheapest nearfield-parallax mitigation).** OpenSfM builds feature tracks -- chains of the same feature matched across multiple images. A twig with extreme nearfield parallax or wind movement would match inconsistently, producing short tracks (2-3 images). A fallen log, path, or structural edge on the ground would match reliably across many overlapping images, producing long tracks. Existing data supports this: 02-16 (snow, good matching) had average track length 5.14; house (poor) had 3.61; uncrop (worst) had 3.35. The good run's features persisted across more images. OpenSfM's `min_track_length` defaults to 2; raising it (e.g. to 4-5) would force features to survive across more views to contribute, preferentially keeping stable ground features and rejecting transient canopy features. Combined with `min_num_features: 30000` (plenty of candidates to filter from), this could be a zero-cost way to bias toward ground features without any external data. **Testable on existing data** with a reprocessing run. More aggressively, `resection_min_inliers` (currently 10) could also be raised to reject images that only match on short-lived features.
- **Active probing for persistent features (extends track-length filtering).** Rather than just preferring long-track features when they happen to appear, actively search for features likely to produce long tracks. This could be a two-pass approach: (1) initial detection + matching + track building; (2) characterize long-track features (where in image, local texture signature, height above DEM); (3) re-detect features biased toward those characteristics, or densify around known long-track feature locations. With 30k features per image there is likely already coverage of ground features among the candidates, but this is a guess -- the feature height analysis (see above) would confirm whether we're detection-limited or selection-limited. **Concept only** -- the simple min_track_length raise should be tried first.
- **Geometric priors as soft constraints in bundle adjustment.** Rather than only filtering features (pre-processing), geometric models could be injected directly into the bundle adjustment as weak cost terms. Three progressively stronger variants:
  - **(a) DEM ground-plane prior:** Add a cost term penalizing reconstructed 3D points that are far from a known ground DEM (e.g. USGS 3DEP). This would reduce overall tilt drift, anchor the ground plane, and gently discourage canopy-height points from dominating the solution. The prior should be very weak (large covariance) since the DEM is approximate and many legitimate points (rooflines, structures) sit above it.
  - **(b) Structural shape prior:** Use a rough CAD model (e.g. SketchUp extrusion of the house footprint + roof pitch) as a soft prior encouraging wall planarity and general building shape. This would NOT clamp the reconstruction to the model -- details, vegetation, garden structures, etc. would still be free -- but would penalize gross wall curvature or corner displacement. Covariance would be set loose enough that the optical data dominates for detail, but tight enough to prevent the ~2 m north-wall corner error.
  - **(c) Bootstrapped reconstruction prior:** Once a good partial reconstruction exists (e.g. the lawn, the house from the south side, or trunk/ground features from the woods), feed it back as a progressively stronger prior for future runs or for reprocessing with additional images. Each iteration tightens the constraint as confidence grows.
  - **(d) Frozen-skeleton localization (strongest form, essential for leafed-in canopy).** Freeze an existing skeleton's 3D points entirely and resect new cameras against them without updating the skeleton geometry. New images don't need to match *each other* well -- they only need enough matches against historical ground features already triangulated in the skeleton. This is localization against a known map, not independent reconstruction. Critical distinction: ODM's `--align` is post-hoc rigid ICP on an *independently completed* reconstruction (useless if the new reconstruction is garbage); Time-SIFT processes all epochs in a shared block but treats all images equally (doesn't freeze the skeleton). Frozen-skeleton localization requires **asymmetric BA** in Ceres (fix skeleton point variables, optimize only new camera poses + optionally new points anchored to the skeleton). May be essential for year-round operation: leaf-in prevents from-scratch reconstruction ~6 months/year, but fleeting glimpses of known ground features through canopy gaps could be enough to place cameras if they're matching against a frozen winter skeleton rather than against each other.
  OpenSfM uses Ceres Solver for bundle adjustment, which supports custom cost functions, so adding point-to-surface distance terms is architecturally feasible. The open question is how to set covariance weights relative to GPS priors (~2-5 m) and reprojection error terms -- too strong and the prior overrides real measurements, too weak and it has no effect. **Untested concept requiring OpenSfM modification**, but the framework supports it.
- **Multi-camera synchronized capture creates a local exception to the nearfield parallax problem within each burst (cross-ref Rekon array).** All of the nearfield parallax analysis above assumes single-camera sequential capture where images are taken seconds apart and meters apart in space. The Rekon 10 multi-camera array ([arm-pods.md](../docs/rekon10/arm-pods.md)) captures 8 synchronized images within microseconds via PPS, with intra-pod baselines of ~4-5 inches. Within each burst: (a) twig features are frozen at one physical position across all 8 images (no wind movement between frames); (b) nearfield parallax from twigs is proportional to the ~4-5 inch camera baseline rather than the meters of displacement between sequential single-camera captures; (c) forward-and-backward cameras capture opposite sides of trees within seconds of passing overhead rather than from separate passes. However, **between successive bursts** (seconds apart, meters of drone displacement), the full nearfield parallax problem returns -- wind moves twigs, the scene changes, and cross-burst feature tracks through nearfield objects will be unreliable. The synchronized array carves out robust local stitching webs within each capture event, but the connections between these webs still depend on stable features (ground, trunks, structures). The track-length filtering and feature-height strategies developed here remain relevant for cross-burst matching. The Rekon house-orbit experiment (Planned next steps) should test how well the intra-burst webs connect to each other and whether the DJI-era filtering strategies are still needed.
- **02-16 vs 02-21 feature contrast hypothesis (extends snow/lighting theory).** The snowy 02-16 run may have succeeded not only because snow is high-contrast, but because snow *masked* low-level canopy noise while the twigs themselves were wet, dark, and poorly lit (low feature attractiveness). By contrast, 02-21's dry twigs under direct side-lighting appeared bone-white and high-contrast -- the strongest features in the frame -- while the bare leaf-litter ground was uniform low-contrast brown. If the feature detector preferentially selected bright dry twigs on 02-21, the reconstruction would be built on unstable nearfield features instead of stable ground features. **Testable** by examining selected feature pairs and their reprojected heights in both runs (requires preserved opensfm/ directories).
- **`min_num_features: 30000` may be a mixed blessing without stricter filtering.** House-2 (30k features) has 158 shots >1 m displacement vs 75 in house (10k features). More features means more canopy matches squeaking through the permissive `resection_min_inliers: 10`. The improvement in reconstructed shots (400 vs 379) may have come at the cost of more high-displacement survivors. The optimal combination is likely 30k features (for ground-feature coverage) paired with strict quality gates (`min_track_length: 4-5`, `resection_min_inliers: 50+`) -- high detection, aggressive filtering. Currently we have high detection and lenient filtering, which is potentially the worst combination for a canopy-dominated scene.
- **02-16 may have selected an entirely different feature population, not just matched better.** 02-16 used default 10k features, worse quality settings, no close-orbit, and still produced the best displacement stats (median 0.52 m) and longest tracks (5.14). If the nearfield parallax theory is correct, the snow/overcast conditions didn't just improve matching -- they fundamentally changed which features the detector *selected*. Wet dark twigs = low descriptor response; bright snow = high descriptor response. The feature detector may have naturally preferred ground features without any configuration changes, because the scene conditions made ground features the strongest signal. The feature height analysis would show whether 02-16 and 02-21 selected from the same population of features (at different quality) or from completely different populations (ground vs canopy). This distinction matters: if it's a different population, then collection conditions are the dominant control and processing interventions are secondary.

**Disproven:**

- ~~Boundary clipping is the sole cause of dropped images~~ -- uncrop dropped more with no boundary (54 vs 46).
- ~~Wider boundary = better reconstruction~~ -- uncrop (auto_boundary, 4x house-2 area) was worse on every metric.

**Next steps:**
- [ ] **Replicate house-2's OpenSfM to measure the spread between identical runs.** Run house-2's
  images and settings twice more (tiles `imageset` template, house-2's boundary, ODM 3.6.2, to the end
  of OpenSfM) and compare shots, CE90 and per-shot displacement across the runs. A spread like house-2
  against uncrop's would mean single-run comparisons here need repeats; a small one would point at the
  unrecorded difference between those two runs (see Conclusion 1's caveat).

- [ ] **(e) Raise `resection_min_inliers`** to 50-100 to auto-reject poorly anchored images. Not an ODM flag; requires editing `opensfm/config.yaml`. Overlaps with north wall task (e/g).
- [ ] Preserve `opensfm/` directory on next run to get per-shot reconstructed feature counts (currently not in exported ODM output on NAS).
- [ ] Consider a run with house-tight boundary + `min_num_features: 30000` to isolate the feature improvement from the boundary change.
- [ ] Investigate whether filtering turnaround images (first/last 1-2 per row) reduces NW drops without losing important coverage. Could combine with resection_min_inliers increase.
- [ ] **Feature height analysis between 02-16 and 02-21.** If we can preserve the `opensfm/` directory from runs of both datasets, examine the selected feature pairs and their reprojected heights. Did 02-16 (snow) select mostly ground-level features while 02-21 selected canopy-level features? Would directly test the nearfield parallax and feature-contrast hypotheses. Requires reprocessing with `--opensfm-keep` or equivalent to retain intermediate data.
- [ ] **Higher altitude + higher overlap test flight.** If nearfield parallax is the dominant problem, increasing altitude (e.g. 40-50 m AGL) reduces the parallax ratio (treetops at 25-35 m vs ground at 40-50 m: ratio ~1.4-1.6x instead of 2.5x at 25 m) and may push twigs below feature-detection resolution. Increasing overlap reduces absolute inter-frame parallax for all objects. Both also apply to the large-scale collection mission (higher altitude reduces total shots and processing time). Tradeoff: worse GSD.
- [ ] **Downsample existing 02-21 images to isolate resolution vs parallax.** Higher altitude conflates two effects: (1) lower pixel resolution (twigs shrink, possibly below feature detection threshold) and (2) flattened parallax ratio (nearfield motion more similar to ground). Downsampling existing images by 2x simulates the resolution loss of 50 m AGL (~2 cm GSD) while preserving the original 25 m AGL parallax baked into the pixel data. Comparing downsampled-reprocessed vs house-2 baseline isolates the resolution effect. If a subsequent real 50 m flight also improves, the delta between that and the downsampled result is the parallax contribution. **No flight required** -- can run immediately on existing data.
- [ ] **Intentional slow shutter test** (speculative). Fly a test pass at ~1/100 s and compare feature detection density at ground vs canopy height to a normal 1/400 s pass. Would validate or reject the selective-blur theory cheaply before committing to a full collection.
- [ ] **DEM-guided feature masking prototype.** Obtain USGS 3DEP or state lidar DEM for the site. For each image, project a ground-elevation surface using camera pose + DEM to create a "canopy probability" mask. Suppress or downweight features detected in high-canopy zones before feeding to OpenSfM. Test on existing 02-21 images to see if it improves matching without a new flight.
- [ ] **Image pair alignment viewer (debug tool).** Take two allegedly-nearby images, rotate both to the same facing direction (nadir-corrected), and display them switching back and forth. With correct alignment this should show a smooth translation-only shift; a misaligned pair would jump to different terrain. Useful for visually diagnosing which image pairs are failing to match and why.
- [ ] **Raise `min_track_length` (cheapest test of nearfield parallax theory).** Reprocess 02-21 with house-2 boundary + `min_track_length: 4` or `5` (default 2) in OpenSfM config. If the nearfield parallax theory is correct, this should preferentially keep ground features (long tracks) and drop twig features (short tracks), improving matching stability especially in the SE and NE. Combine with existing `min_num_features: 30000` to ensure enough candidates survive the filter. Compare track length distribution, displacement stats, and dropped images to house-2 baseline. This is the **cheapest possible test** of the nearfield parallax theory -- no new flight, no code changes, just a config parameter.
- [ ] **Geometric priors in bundle adjustment (research).** Investigate adding soft geometric constraints to OpenSfM's Ceres-based bundle adjustment: (a) DEM ground-plane prior, (b) SketchUp house extrusion as shape prior, (c) bootstrapped reconstruction prior from earlier runs. Key research question: how to set covariance weights relative to GPS and optical terms. Start by reading OpenSfM's reconstruction code to understand the existing cost function structure and where point-to-surface terms could be added.

### Weak resections on ODM 3.6.2 (2026-11 cluster runs)

Runs are under `mapping-sim/runs/` on the datasets share, each with `opensfm/` kept. Displacement here is horizontal distance from the EXIF GPS position.

**Confirmed:**

- **Removing one bad group moves the failure to other weakly placed images.** The `-odm362` baseline placed grid DJI_0010-0019 17-44 m off. Their matches to each other agree with the EXIF poses, but their links to the rest of the grid mostly do not. Without 0009-0020 the run's median displacement fell from 1.42 to 0.59 m, and the grid east of E 40 m went from 3.2 m off and 3.2 m low to 0.9 m off and 0.3 m high. But eight other grid images were placed 7-25 m off, each with 10-39 resection inliers: 0819-0821, 0841, 0859, 0939, 0990, 0008. Every image more than 7 m off is among the 32 placed with fewer than 40 inliers.
- **The weak images are not short of features or candidate pairs.** All 434 images hit the 30,000-feature cap. The weak grid images had 16-25 candidate pairs (grid median 20). They kept 1-9 partners after robust matching (median 9), and 107-772 of their features had a surviving match (median 1,756). All ten are frame-filling bare canopy over leaf litter. They are 11-26 m inside the grid edge (grid median 22 m), in four clusters over the woods, not on the perimeter.
- **The close-orbit wall frames recover once the rest of the solve is right.** DJI_0629-0634 were 16-86 deg off the EXIF prior in the baseline and 3-9 deg off in the pruned run. DJI_0635 (bare brick) and DJI_0636 (the wall corner against sky) stay 95-97 deg off.

**Current theories:**

- **Matches that survive the full-image ratio test are scarce on canopy frames, not wrong in kind.** In repetitive branch and leaf texture, a feature's best and second-best candidates in the whole other image look alike, so the ratio test rejects the match. Among features that did match, the share rises with feature scale: the largest-scale sixth holds 22% of matched features grid-wide and 30% on the weak images. My inference is that raising the 30,000 cap would mostly add fine-scale features, which match worst here. Untested.

- **At 40 inliers the misplaced images stop joining the model, and the east grid comes apart.** `-prune-min40` against `-prune0009-0020`:
  - All eight images that were 7-25 m off are now within 1 m of their GPS. 0840, 0841, 0859 and 0939 resected with 41-108 inliers, but into partial reconstructions, not the main one. 0819/0820, 0842/0843 and 0959/0990 are two-image partials.
  - OpenSfM made 22 partial reconstructions (6 before). The main one has 270 shots against 344. The rest are 81 shots in 21 pieces of 2-29, in the same frame only through each piece's GPS: the grid east of E 35 m (0823-0872, 0897-0903, 0934-0941, 0972-0979), a few western pairs (0715/0716, 0954/0955, 0881/0886, 0960/0989), and close-orbit 0629-0634.
  - 78 images not reconstructed (50 before).
  - Over the 342 shots in both runs' final files, a similarity fit (scale 0.9995, 0.68 deg) leaves median 0.14 m (grid), 0.11 m (orbit), 0.12 m (close orbit); the fit absorbs the partials' GPS placement, so it does not separate shape change from regrouping.

- **`-prune-min40`'s connected model, on its own, is consistent with GPS, the attitude prior, and a rectilinear house.** The 270 shots of its main reconstruction, and the 486,478 sparse points seen only by them (1,204 more are shared with partials and left out):
  - Camera centres against EXIF GPS (topocentric, same flat-earth conversion as OpenSfM's): horizontal median / p90 / max 0.50 / 0.80 / 1.88 m (grid, 164), 0.54 / 0.93 / 1.59 m (close orbit, 64), 0.38 / 0.49 / 0.54 m (orbit, 42). A similarity fit to GPS gives scale 0.9998 and 0.01 deg.
  - Attitude against the DJI prior (`C @ prior_R(yaw, pitch, 0)`, whose own error against solved poses was median 5.4 deg): median / max 3.5 / 13.4 deg (grid), 4.3 / 14.5 (close orbit), 4.9 / 7.1 (orbit).
  - Grid cameras in the model span E -47..39 m, N -52..53 m.
  - Points 1-4 m above the run's DTM outline the house. Its walls run at azimuths 30.3 and 120.3 deg; line fits on wall segments give 1.2-2.6 cm rms, perpendicular to 0.2 deg. In those axes the NNE wall (u = 9.42 m, 9.5 m long, 326 points) has 1 m bin medians within 5.4 cm of each other and tilts 0.07 deg; the SSW wall (u = -12.33 m) within 0.7 cm. NNE to SSW wall: 21.75 m. These are internal checks; the footprint has not been measured.
  - Plots: `min40-core.png`, `min40-house-axes.png` (not committed).
  - Dense cloud of `-prune-min40` (`odm_filterpoints/point_cloud.ply`, 34.3M points; it includes the partials): points 1-4 m above the DTM in 5 cm plan bins give the same outline as the sparse points. Points within 25 cm of each main wall plane, 25th-75th percentile offset spread: SSW 1.5 cm, WNW 3.1 cm, ESE 8.5 cm, NNE 17 cm; the NNE face fills 5% of 1.5 cm cells at the plane, the others 21-32%. On SSW and WNW patches at 12 mm cells, brick courses, darker individual bricks and window outlines line up with the undistorted photo that sees each patch most squarely (by eye, not measured). Window glass has no points.
  - **Decision (2026-11-14): this connected model is the initial baseline geography** for the house. The perimeter is rectilinear and closed. What a geolocated house model gets from it depends on densification and on later fixed-anchor fitting of the left-out frames.
  - Its definition and build (the 270-shot list, the scripts for each step from `-prune0009-0020` on, the submitted workflows, and the core-only dense run `-prune-min40-core`) are in `mapping-sim/baselines/bond-2026-02-21-house-2-min40-core/` on the datasets share, with a README.

**Next steps:**

- [x] Compare `-prune-min40` with `-prune0009-0020`: which images it leaves out, displacement, the east-side grid, and the close orbit. See the finding above.

### Anchored localization of hard frames (second pass)

A concrete form of frozen-skeleton localization (Reconstruction quality, theory (d)), for frames the main solve rejects or places badly: canopy and leaf-litter grid frames, and bare-wall close-ups. Goal: texture and depth for the woods floor and the house walls, from frames that cannot carry their own weight in the joint solve.

**Mechanism:**

1. **Anchors.** Take a reconstruction whose shots pass the gates (within 3 m of GPS and 15 deg of the EXIF prior), and keep only 3D points with plausible locations. Plausible means height above the run's DTM (-0.5 m to 20 m), tracks seen by several shots, and a small reprojection error. Tie points like the roof edge and foundation perimeter should come out of this filter automatically, without being labelled.
2. **Prior pose for each hard frame.** GPS position, with heading and pitch from DJI XMP. The camera points about 13-15 deg below `GimbalPitchDegree` on every set, and its azimuth follows `FlightYawDegree`, not `GimbalYawDegree`. With a fixed camera-side rotation fitted on good shots, the prior is within a median 5.4 deg (p90 11.8 deg) of the solved attitude.
3. **Pose-guided matching against the anchors.** Project each anchor point into the frame from the prior pose. Match its descriptor only against the frame's features inside a window sized to the prior's error, instead of against the whole image. Then fit the pose with outlier rejection, narrow the window, and repeat.
4. **The anchors do not move.** Only the frame's pose is solved. A frame is accepted if enough inliers agree to within a pixel or two, and its acceptance and evidence are recorded.
5. **Into the map.** Accepted poses are added to `reconstruction.json`, and ODM is restarted from the dense stage. Whether the frames add usable surface in the woods or noise shows in the dense cloud and the DTM.

**What exists in the stack:**

- OpenSfM's resection (`reconstruction.resect`) is a RANSAC absolute-pose fit against points already in the reconstruction. An accepted image then joins the reconstruction and every later bundle adjustment. No mode holds the existing reconstruction fixed while placing new images.
- Upstream OpenSfM has a pairwise guided matcher (`matching._match_descriptors_guided_impl`). Given a relative pose, it brute-force matches only feature pairs within `guided_matching_threshold` of each other's epipolar line. GitHub code search found no caller that supplies the pose, and ODM exposes no option for it. The ODM 3.6.2 OpenSfM config has the `guided_*` parameters.
- So the pass is our code. Matching image-to-anchor-point by reprojection constrains each candidate to a window around a point, which is tighter than a line.

**Why the bricks may work this way:** 0635/0636 failed on relative pose, where a flat wall cannot fix two cameras against each other. Placing one camera against known 3D points on a plane does not have that problem.

**Chaining forward:** accepted frames could triangulate new points that anchor another layer of frames. Each layer is a separate pass with its own gates and review, and points from a layer are marked with the layer that made them. A layer is only used if it passes its gates.

**Layers (design, 2026-11-15):**

- Each pass writes one layer directory: the frames it accepted (poses), the new points it triangulated, the observations behind both (image, feature, point), per-frame evidence, and a manifest. Every shot and point carries its layer number.
- The anchor reconstruction is never edited. The next pass reads the anchors plus every accepted layer as its fixed set; dropping a layer that a later check rejects is deleting its directory and rerunning what came after.
- A located frame adds no anchors by itself: it was placed against points the anchors already had. What the next layer can use is the points triangulated from features the anchors do not have, seen by a new frame and by an anchor frame or another new frame. So each pass is location, then triangulation, and the triangulation is the bridge.
- Merging is a last step: the anchors plus the chosen layers written as one `reconstruction.json` for ODM's dense stage.

**External priors:** the house walls are close to flat and straight, and the building's overall size is known. These can be used first as checks (do anchor points on a wall fit a plane? do the corners match the footprint?), and later as constraints if we choose. The footprint measurement for the north-wall corner is still open.

**Reproducibility:** fully declarative is too much for one-off heuristics, but thresholds with no trace cannot be recomputed or tuned. Proposed middle ground:

- The pass is a script in a repo. Its parameters live in a small file next to it. Every threshold is either a named constant with a reason, or derived from the data by a stated rule (e.g. the match window is the p95 of prior-vs-solved angle on gated shots), with the derived value recorded.
- Each pass writes a manifest into its output directory. It records the code commit, the anchor reconstruction's path and SHA-256, the parameters, the derived values, and per frame the decision with its evidence (inliers, residual, offset from the prior, which gate it passed or failed).
- Manual review is an overrides file (image, accept/reject, reason) that the pass reads, so a hand decision is visible and survives a rerun.
- A manifest whose anchor hash no longer matches its input is stale. That is the signal to recompute.

**Next steps:**

- [x] Build the pass on the anchors from `-prune-min40`'s 270-shot connected model (its GPS-placed partials are not anchors); first targets are the 78 frames it leaves out, the 81 in partials, and 0635/0636. Layer 1 run 2026-11-15 (unconfirmed but possible, from ad hoc analysis; `layers/01/` in the baseline directory):
  - Anchors: the core's 486,478 points filtered to 198,795 with 3 or more views within 2 px and 0.5 m below to 20 m above the DTM. Prior from EXIF, with the fitted camera-side rotation: median 3.5 deg, p95 8.5 deg from the core's solved attitudes; GPS median 0.47 m, p95 0.93 m horizontally.
  - Of the 164 frames outside the core, 111 were not tried: their prior sees fewer than 40 anchor points. 53 were tried; 3 were accepted (grid 0728, 0959, 0960, west of the house), with 48-73 inliers, median residual 1.0-1.3 px, 0.2-0.6 m from GPS and 3-6 deg from the prior. They add 112 points, 101 of them two-view.
  - 42 got no seed pose: the wide-window guided matching kept 0-71 matches, against 200-6,400 anchor points in view. That includes close-orbit 0629-0636 (3-16 matches each, against 2,000-4,600 points). 8 fell short of 40 inliers (12-27, with 0.3-1.1 m from GPS and 3-10 deg from the prior); 0842 had 6 and was 3.4 m off.
  - Check on the matcher: six core frames held out of the anchors (close orbit 0628, 0637, 0660; grid 0727, 0760; orbit 0040), with priors 1.4-7.0 deg and 0.4-1.0 m from their solved poses. Wide-window matching under the prior gave 52-5,222 matches within 4 px of the solved projection, from 89-5,460 kept. 0628, beside the 0629-0636 corner, gave 52 of 89 against 5,957 points in view. Where few matches survive, it is at the ratio test inside a 500-950 px window on the frames' content, not a failure elsewhere in the pass.
  - Targets are chosen by what they add, not all of them: frames that see a gap in the core's coverage, or that would bridge to such a frame in a later layer of the iterated fixed-position expansion. Running every candidate once is optional.
- [ ] Dense restart with the accepted frames added; compare the dense cloud and DTM in the woods and on the walls against the run without them.

### Dense cloud and mesh resolution (2026-11 cluster runs)

On the `-prune-min40-core` baseline; the runs are the `-mesh8m`, `-mesh16m`, `-d13` and `-ultra-tiles` rows of the experiments log. Each was run once.

**Observed:**

- **Mesh-size cap, core run.** Poisson at depth 12 produced 31.85M faces, which ReconstructMesh decimated to 3.78M (`--mesh-size 2000000`; the target is twice the mesh size), per the run's `log.json`. Face size against point spacing: see the ad hoc figures below.
- **Larger meshes, OOM-killed after meshing.** The 15.7M-, 31.5M- and 171.3M-face runs each wrote `odm_meshing/odm_mesh.ply` and were then OOM-killed at the 56Gi limit; each `odm_texturing/` holds only the conf and an empty `tmp/`, which places the kill in or at the start of texturing (inferred; the pod logs are gone). Sampled peaks from Mimir (`resources/` in each run) are 51.7, 47.6 and 46.2 GiB; the samples miss the moment of the kill. The core run textured 3.78M faces in 338 s, with a sampled peak of 23.7 GiB for the whole ODM step.
- **Meshing time.** 510-523 s at depth 12 for all three cap settings; 1,997 s at depth 13. Poisson's octree spans the cloud's bounding box, so each extra level halves the cell size. The depth-13 mesh's geometry has not been compared with depth 12.
- **Ultra tiles, one at a time on lancer** (from `tile-NNNN.log` beside the scenes; points are after `--filter-point-cloud -20`):

  | Tile | Images | Densify | VmPeak densify / filter | Points, ultra | Points, core | Ratio |
  |---|---|---|---|---|---|---|
  | 0002 | 5 | 53 s | 4.0 / 2.7 GB | 2,273,846 | 791,999 | 2.87 |
  | 0000 | 6 | 1 min 39 s | 4.4 / 2.4 GB | 1,615,555 | 285,224 | 5.66 |
  | 0005 | 6 | 1 min 38 s | 4.4 / 2.3 GB | 1,619,146 | 285,224 | 5.68 |
  | 0006 | 22 | 5 min 34 s | 9.1 / 3.7 GB | 9,471,280 | 2,385,809 | 3.97 |
  | 0001 | 31 | 6 min 22 s | 9.5 / 4.0 GB | 12,056,321 | 3,702,273 | 3.26 |
  | 0003 | 138 | 36 min 36 s | 30.5 / 12.4 GB | 71,564,692 | 18,827,347 | 3.80 |
  | 0004 | 172 | 45 min 26 s | 36.2 / 13.6 GB | 79,021,523 | 21,131,015 | 3.74 |

  The job ran 112 min. Each tile's run computes depth maps for its own images, so images in both 0003 and 0004 are computed twice; ODM's own tiled path computes them once for the scene. The tiles have not been merged or meshed.
- **The back porch (SE corner, above the one-car garage)** reads as polygon-starved or low-coverage in the core run's textured mesh (Seth, viewing the GLB).
- **Unconfirmed but possible, from ad hoc analysis (2026-11-16 session, scripts not kept):**
  - Median face edges in the core mesh of 5.7-7.1 cm on the porch, walls and roof, against point spacings of about 0.7-1.3 cm; octree cells of 2.05 cm at depth 12 and 1.02 cm at depth 13 over an 83.9 m cloud extent.
  - In the box u -12.2 to -6.4, v 8.6 to 11.7, z 325.5 to 329.5 (house axes: u along grid azimuth 29.73 deg, v at +90 deg; ODM frame, z absolute), summed over the tiles: 1,622,968 ultra points against 402,396 core.
  - In sections through the porch, floor, walls and step land on the same lines in core and ultra, and tiles 0003 and 0004 agree where they overlap. The clutter appears as the same 10-30 cm bumps, filled in more densely, in visibly thicker bands in ultra.
  - Core porch points have a median of 4 views. The closest close-orbit view in each 60 deg sector is 71-85 deg off vertical at 9-26 m; two of those six do not see the porch (0683 sees the wall, 0628 the roof), and the ones that do are from the yard side, where the edge planters hide the floor behind them. A count of 117 core shots with the porch in frame had no occlusion test.
- **What is on the porch** (by eye, in close-orbit DJI_0657, 0661, 0663 and 0671 and grid DJI_0928): a black metal gazebo frame of thin tubes, mesh and wire chairs and round wire tables, black raised planters on thin legs along the edge, a tarp, a white cabinet, buckets and crates.

**Current theories:**

- **The porch clutter is thin, see-through or low-texture, which patch-match stereo does not resolve.** Through mesh chairs or the gazebo each view sees a different background, so the views disagree on depth and the consistency filter drops those points; tubes a few cm across are a few pixels at the depth-map resolution; the shaded black planters have little texture. Consistent with the ad hoc sections and the ultra result above; untested against the points.
- **New viewpoints, more than more of the same ones, may add solid thin objects.** Low views from the house side, which nothing covers now, would add agreeing pairs on tubes and legs and see past the edge planters. Wire thinner than a pixel at these ranges stays unresolved at any view count. OpenMVS densify is patch-match only and does not use silhouettes.

**Next steps:**

- [ ] Sections through the mesh16m and d13 meshes on the porch, against the core mesh.
- [ ] An occlusion-tested view count per porch point, with the core mesh as the depth buffer.
- [ ] Sections through the gazebo and chairs, to see whether those points are missing or present but scattered.

### First campod reconstruction: 2026-12-06-four-no-cap (stepped rotation, then over the woods)

A calibration flight, not a collection: hover at about 12 m over the walkway, a stepped yaw rotation
(FC 369-442 s, frames 54-126), then a climb and excursion about 84 m out over the woods and back,
very windy. Pods ne, nw, se (sw's camera timed out before takeoff). Runs on the datasets share under
`mapping-sim/runs/`: `flight-2026-12-06-four-no-cap` (all 996 stills, CAM priors, ODM to the end of
OpenSfM, unmasked, no rig -- each still's pose free); its review in `review/` (coordinator
`mapping/reconstruction-review.ipynb`) and a lens fit on the rotation stills in
`lens-calibration-rotation/`. Each was run once.

**Observed:**

- **One reconstruction of 993 of 996 stills**; the three left out are se's first stills of the climb.
  OpenSfM's own fit to the priors: CE90 0.39 m, LE90 0.83 m. Mean track length per still 94 in the
  rotation, 30 over the woods.
- **Residual against angle off axis rises smoothly**, binned by the angle the observed pixel implies
  through ODM's lens: median 1.9 px at the centre, 2.9 at 55-60 deg, 3.3 at 60-65, 5.0 at 65-70 (24k
  observations), 99 observations past 70 deg. The frame's sides are at about 62 deg and its corners
  about 72 deg. Binning by where the solved point projects instead shows a ~1000 px jump past 70 deg
  that is badly placed points, not the lens.
- **campod-se sees the vehicle**: a ribbon-cable loop and bracket at lower right and a shape at lower
  left, 4.6% of the frame (`mapping/vehicle_mask.py`; mask on the share in
  `mapping-sim/inputs/masks/2026-12-06-four-no-cap/`). ne and nw see nothing of it.
- **Points that hold, and points that don't.** 6,741 of 1.18M points have an observation over 300 px.
  Against the rest their consistent views span a median 0.96 deg of ray angle (2.37), a 0.18 m baseline
  (0.62 m -- the pod spacing), with the same structure-tensor corner ratio (0.44) and less texture.
  Across all points, an observation agrees to 2-5 px within about 6 deg of the view directions that
  define its point and is over 100 px past about 11 deg. By eye on a sample (Seth): the badly placed
  points that are not amorphous leaf litter sit on occlusion boundaries (a far surface's edge cut by a
  nearer one, which looks the same from different angles while showing a different piece of the far
  surface) or along long joins between planes, not on anchored corners.
- **Stills over the woods hold on less**: median 2,744 consistent observations and 0.66 frame coverage,
  against 10,306 and 0.94 in the rotation; same-capture ties 1,530 against 5,211.
- **The rig is rigid to a few tenths of a degree in the rotation**: each pod pair's relative rotation
  per capture is within a median 0.12-0.14 deg of its mean (max 1.7). The first five captures after
  liftoff were 8 deg off and came back; read as fit error (Seth). Solved mount azimuths from the FC
  body: ne 33.4, nw 336.5, se 151.6 deg (model 45, 315, 135); depressions 70.8, 70.5, 66.1 (model
  69.5). A rotation common to all pods cannot be told from an FC yaw offset in this flight.
- **Lens, rotation stills only** (`mapping/lens_calibration.py`, pooled, two starts agreeing): f
  2029 px and shape 0.23 (equidistant 0, stereographic 0.5), against ODM's own 2105-2110 px -- about
  3.6% in scale from 30 to 70 deg, unresolved. That fit's reach (p99 65-66 deg) was limited by its
  20 px gate against ODM's lens and by how few observations exist out there.
- **Body rate in the rotation's dwells** (FC IMU at about 25 Hz): yaw settled in about 0.5 s of the
  stick, but roll and pitch from the wind kept the total rate over 2 deg/s for most of each dwell.

- **The masked rotation-only run against the all-stills run** (`flight-2026-12-06-four-no-cap-rotation-under-10`,
  165 stills under 10 deg/s; review notebook on both): in the rotation, median / p90 residual 1.59 / 4.3 px
  against 2.16 / 7.5 px, 11.6% of observations over 4 px against 24.5%, 19 badly placed points against
  6,741. Its whole solution sits 17.7 deg from the all-stills run's as one rotation (15 deg of yaw, 9 of
  tilt), the same for every shared still to 0.1 deg: its camera centres span 0.4 x 0.4 x 0.8 m, too little
  for position priors to fix a heading or tilt (inference). Pod-to-pod rotations, which no world frame
  enters, agree between the two runs to 0.15-0.37 deg.
- **The priors' heights came from the baro.** `CAM.Alt` is the EKF's height, which was baro on this flight
  (`EK3_SRC1_POSZ` 1), given to ODM at the receiver's stated 3-4 cm. Against each height source, after one
  offset each, the all-stills run's solved camera heights in the rotation spread (robust sd): rangefinder
  4.4 cm, RTK-fixed GPS 8.8 cm, the EKF 1.0 m, baro 0.68 m; in the climb the rangefinder 4.6 cm. Where the
  images fix height, the solve followed the rangefinder against the priors. No time lag within 0.6 s and
  no change from 1 Hz to 25 Hz EKF moves these (`mapping/height-sources.ipynb`, `height-sources/` in both runs).
- **Pod mounts, free-floating** (`mapping/rig-extrinsics.ipynb`, all-stills run, the rotation): azimuth /
  depression / roll ne 33.5 / 70.8 / -3.8, nw 336.6 / 70.5 / -1.1, se 151.3 / 66.1 / +2.4 deg against the
  model's 45 / 315 / 135 at 69.5 / 0. Each still's mount scatters 0.71 deg (median) against the EKF attitude
  at 25 Hz and 1.62 deg against the once-a-second `CAM` attitude the priors interpolate; best time lag 0.02 s.
- **Pod mounts, as a rig** (`mapping/rig_calibration.py`, `mapping/rig-calibration.ipynb`; one mount per pod and
  a correction to the FC pose per capture, heights from the rangefinder): 456 pose parameters against the
  free fit's 1,314, median residual 2.16 px against 1.97 (ODM's own 2.19 on the same observations); the rise
  spread over captures (median 0.19 px). Orientations agree with ODM's to 0.22 deg (median) and centres to
  3.6 cm after one rotation and offset; pod pairs to 0.22-0.45 deg. All three azimuths come out about 5.3 deg
  below the free-floating values together, and the fitted FC yaw corrections scatter 0.80 deg per capture
  (roll 0.20, pitch 0.16). On synthetic captures (`test_rig_calibration_recovers_known_mounts`) a pure hover
  fixes the pods' mounts relative to each other and the lever arms but leaves a rotation of all of them about
  the vertical weakly held (0.74 deg off), traded against a rotation of the whole scene; a 10 m lateral leg
  brings it to 0.05 deg. Hence coordinator#922's lateral leg.
- **The whole flight, masked, on ODM's defaults** (`flight-2026-12-06-four-no-cap-masked`) was OOM-killed in
  `odm_orthophoto` after 10 h. With no boundary its cloud spans 9 x 16 km: about 680 points lie over 2 km out
  (from a 1-in-20 sample), which sized the 3D mesh (8,930 faces), a 5.7 h 2.5D mesh, and the orthophoto. On the
  settled settings with a 148 x 86 m boundary along the track (`flight-2026-12-06-four-no-cap-settled`) it
  completed through `odm_report` in 5 h; `--boundary` crops the dense cloud in `odm_filterpoints` (ODM 3.6.2).

- **The 2026-12-13-autocal dry run's solve is tilted about 24 deg east-west** (`flight-2026-12-13-autocal-se-sw-calibration`, se and
  sw): each rotation's turning axis lies 24.0 / 24.5 deg from the solve's vertical, leaning west, against 2.6-3.0 deg
  on 2026-12-06's excursion-anchored runs. The solve turns 330 deg per revolution about its own vertical, and its
  captures wander 0.26-0.33 m east-west but 0.03 m north-south; inside the solve se and sw hold to 0.04 deg. Its
  positions lie on one north-south line (two hovers about 5 m apart), which leaves rotation about that line free:
  degenerate geometry that the tight priors should still have constrained. Hence an L-shaped leg (coordinator#922).

**Current theories:**

- **Most points are triangulated from views close in direction**, so their depth is weak, and far
  views disagree either because they are wrong matches (litter, occlusion boundaries, long joins) or
  because they are right matches against a wrong depth that OpenSfM then rejected. Re-triangulating
  each point from all its observations would tell these apart; not run.
- **Rolling shutter is in the residuals at these rates.** Readout is 68.1 ms; at the rotation's
  median 4.7 deg/s that is about 11 px of shear across a frame, by arithmetic. coordinator#903 asks
  whether ODM's correction handles it.

**Next steps:**

- [x] The masked rotation-only run against the all-stills run (above).
- [x] The whole flight, masked, through to ODM's report: `flight-2026-12-06-four-no-cap-settled`; its review is
  to read.
- [ ] The re-triangulation test above; layer 3 of the review (height above local ground, range, how
  concentrated the observations are).
- [ ] The lens fit re-gated against its own lens until its reach stops growing; refit without
  position priors to test the 3.6% scale.
- [ ] The free fit again with rangefinder heights in its priors; the rig fit's residual rise against body rate
  (rolling shutter, coordinator#903).
- [x] Fly the stepped rotation without pilot input: 2026-12-13-autocal, two rotations in Auto with a hand-flown
  leg of about 5 m between them; ne and nw had their lens caps on, so a refly with all four. Its se and sw
  stills are the dry run of the calibration (coordinator#922).

### Seasonal canopy leaf-in and collection viability

**Confirmed:**

(none yet)

**Current theories:**

- **Full leaf canopy may make grid-based photogrammetry of the ground unviable in wooded areas.** Bare twigs are thin and partially transparent to the camera at many angles; a leafed-in canopy is an opaque, continuously shifting barrier. Even with near-zero wind, leaves shift enough between frames (2 s interval at minimum) to destroy feature consistency. All current analysis is from bare-canopy winter collections. Green tips were already visible on twigs at the time of the late-Feb crash, so the window for bare-canopy collection may be closing.
- **Video capture with intelligent frame selection may be the key enabler for leafed-in conditions.** Switching from 12 MP stills (2 s minimum interval) to 4K video (30 fps = 0.033 s interval) would allow post-hoc selection of frames where gaps in the foliage expose the ground. This is qualitatively different from still capture: instead of hoping a still coincides with a gap, you can search a continuous stream for the best visibility. Tradeoffs: 4K is ~8.3 MP (30% resolution loss), H.264/H.265 compression degrades fine texture detail (harmful for already-weak ground features), rolling shutter in video mode adds geometric distortion, and GPS metadata is less precise (~1 Hz SRT vs per-frame EXIF). For grid collection, stills likely remain superior in bare-canopy conditions; video may become essential once leaf-in makes still-frame ground visibility unreliable.
- **Higher altitude may help by looking "through" more canopy gaps.** At nadir, the camera sees through the canopy wherever there's a vertical gap. Higher altitude means a narrower cone of view per pixel, so each pixel integrates less canopy at oblique angles. But this is speculative and may be a small effect compared to the opaque coverage of a full canopy.
- **The close-orbit (within tree line, low altitude) may become the only reliable way to capture the house in summer.** Below the canopy, leaves are not between camera and subject. But the flight path is constrained by tree trunks and branches, and the crash risk is higher.
- **Seasonal "skeleton" collection strategy.** At the limit, the bare-canopy window (roughly Nov-Mar) may be the only time we can reconstruct from scratch with full ground coverage. Summer collections would then align into the winter skeleton reconstruction -- updating point clouds and textures with current imagery but not attempting to solve geometry independently. The winter reconstruction becomes the persistent structural prior; summer collections add seasonal detail (leaf color, garden state, snow/ice) and detect changes (construction, drainage work, tree removal) without needing to re-derive the underlying geometry. This is a specific instance of the bootstrapped reconstruction prior concept, driven by the physical constraint that the canopy makes independent reconstruction impractical for ~6 months of the year.

**Disproven:**

(none yet)

**Next steps:**

- [ ] **Determine the bare-canopy collection window** for this site (roughly Nov-Mar in western PA, but varies by species). Note leaf-in progress on each flight.
- [ ] **Test video capture on a close-orbit** as a lower-risk experiment (slow speed, less rolling shutter, closer to subject so compression artifacts matter less). Compare frame-extracted reconstruction quality to still-capture close-orbit.
- [ ] **Investigate DJI video quality settings** (bitrate, I-frame interval, D-Log/D-Cinelike for flat color profile that preserves detail). Higher bitrate and shorter GOP (more I-frames) reduce compression impact on feature matching.
- [ ] **Consider leaf-in as a forcing function** for the DEM-guided feature masking and higher-altitude strategies. If ground visibility is intermittent, intelligent frame selection + DEM-aware feature filtering may be the combination that makes summer collection viable.

### Barometric altitude drift / tree collision

**Confirmed:**

(none yet)

**Current theories:**

- **Warm-sensor barometric drift.** Drone was brought from warm indoors (~70 F) into ~40 F damp air and launched quickly (routine is fast). The barometric pressure sensor would have been reading warm-air pressure at launch, then cooled rapidly in flight. As the sensor cooled, it would read increasing pressure (cold air is denser), which the flight controller interprets as descending -- causing it to *not* climb enough or to actively descend to maintain the "altitude" reading. This would produce a systematic low bias that grows over the first few minutes of flight. Previous flights were in colder weather with more setup time, allowing the sensor to equilibrate before launch.
- **Approaching weather front.** Heavy rain started within minutes of the crash. A dropping barometric pressure (low-pressure system moving in) would cause the drone to read lower-than-actual pressure at ground level but have calibrated against the higher launch-time pressure, making it believe it is higher than it actually is. This effect compounds with the warm-sensor drift. However, pressure was presumably already low at launch time, so the delta during the short flight may have been small.
- **Inaccurate terrain model in flight plan.** DroneLink plans altitude based on a terrain model (SRTM or similar). If the model underestimates tree canopy height or local terrain features, the planned altitude could route through canopy. The first near-miss (turnaround, manually raised) suggests the plan itself may have had marginal clearance.

**Disproven:**

(none yet)

**Next steps:**

- [ ] **Replace damaged prop blades.** At least two shattered; inspect remaining blades for cracks or nicks. Buy spares to have a full set of replacements on hand.
- [ ] **Post-crash camera/gimbal calibration check.** First flight after repair should assess whether camera calibration has changed (impact could shift lens relative to sensor, alter gimbal alignment, or crack UV filter). Compare EXIF focal length and any in-flight calibration readouts to pre-crash values. If possible, shoot a known target (checkerboard, building corner) and compare to pre-crash images.
- [ ] **Short targeted test flight as first post-crash mission.** Fly just the close-orbit (which we wanted to test in isolation anyway) rather than a full grid. This limits risk, tests camera/gimbal health, and produces a useful comparison dataset (close-orbit only vs close-orbit + grid). Fly at a conservatively higher altitude or in an open area first to verify altitude hold.
- [ ] **Barometric equilibration protocol.** On future flights, power on the drone outdoors and wait 3-5 minutes before launching to let the barometric sensor equilibrate to ambient temperature and pressure. Note ambient temperature and weather trend in the flight log.
- [ ] **Verify DroneLink terrain model accuracy.** Compare the planned flight altitudes to actual tree canopy heights in the collision area using the existing DSM from the uncrop run. If the terrain model (SRTM) significantly underestimates canopy height, add a safety margin to planned AGL or switch to a higher-resolution terrain source.
- [ ] **Check blade balance after replacement.** Mismatched or poorly balanced replacement blades can cause vibration that affects camera sharpness and gimbal stability. Verify all blades are from the same batch/manufacturer.

### Rolling shutter (DJI imagery and the campods)

Tracked in coordinator#903. The campod sensor reads out in 68.1 ms (`analysis/image-quality-experiments.md`).

**Confirmed:**

- **ODM's correction is translation only, and for campod stills does nothing.** From the code (ODM 3.6.2 and its
  OpenSfM `c5328439`, `opensfm/actions/rs_correct.py`; coordinator#903): after a first reconstruction it moves
  each camera centre by velocity x readout x the row's offset from the middle row, rewrites the features, and
  reconstructs again. There is no rotation term. The velocity comes from speed tags in EXIF/XMP, else from
  consecutive shots of the same camera; campod stills have no speed tags and the pods' stills interleave, so
  every velocity is zero. coordinator#958 writes each still's EKF velocity as the tags ODM reads.

**Current theories:**

- **Rolling shutter distortion may be present but sub-pixel at this GSD.** The DJI Mini 3 Pro has a rolling shutter sensor. At 5.6 m/s with an estimated ~26-30 ms readout, forward-flight displacement is ~15-17 cm (15-17 pixels at 1 cm GSD). This would produce systematic affine shear (parallelogram distortion) in every image. ODM was never run with `--rolling-shutter` enabled, and no RS artifacts were specifically identified in the diagnostic work so far. The problems documented (autofocus, nearfield parallax, turnaround instability) are not RS artifacts. RS distortion may exist but be absorbed by the bundle adjustment without explicit correction.
- **Uncorrected, a frame is internally inconsistent, so correcting it should raise the inliers of a good solve or
  improve a bad one (Seth).** The solver otherwise splits the difference, drops some observations, or keeps them
  at high error.
- **Off-axis campods see zoom and shear from translation, and in steady flight it is reversible (Seth).** A camera
  looking 45 deg off track sees the readout's translation partly along its axis (scale changing row to row) and
  partly across it (shear). Both follow from the velocity, the mount and the row time, so in steady straight
  flight each camera's distortion can be undone. Rotation is not corrected by ODM, so it is kept down instead.
- **Rolling shutter is one more reason observations thin out toward the edges (Seth).** Corners carry
  the most shear (the readout rows furthest from the pose's instant), the most lens distortion and the
  most extreme angles off the axis, so OpenSfM drops them. That is right for the solve, but leaves the
  outer lens uninterrogated (2026-12-06: observations thin past about 60 deg; the lens fit's reach
  stopped at about 65). Distortion grows with radius and shear with row distance, so the top and bottom
  edges carry both and the side edges mostly distortion. **Prediction:** the solved poses sit toward the
  frame-centre-time pose, not randomly about the priors. So far:
  - 2026-12-13-map-attempt-2's positions sit on their first-row-time priors along track to 0.000 m
    (se 0.002) against a predicted 0.10 m lead. The tight RTK priors may dominate position, so this does
    not separate the cases (coordinator#903).
  - 2026-12-06's orientation lag scan (`rig-extrinsics.ipynb`) found +0.02 s from the first row, between
    the first and middle rows, at a 0.02 s step.
- **The DJI's -70 degree forward-facing gimbal angle reduces RS relative to nadir.** Forward velocity partially along the camera's line of sight gives ~12% less RS displacement than a pure nadir camera at the same speed (cos^2 geometry). This is relevant as a baseline comparison for the Rekon multi-camera array, where cross-track cameras see slightly more RS (see [arm-pods.md](../docs/rekon10/arm-pods.md) rolling shutter section).

**Disproven:**

(none yet)

**Next steps:**

- [ ] **Synthetic rolling shutter, per camera.** Render it in the sim with each campod mount's look direction
  (the sim does not render it today; `mapping/sim/README.md` says where it would go), then test whether we can
  reverse it ourselves, and how ODM handles it with the speed written (coordinator#903).
- [ ] **Filter for it (Seth):** rotation is not corrected, so keep it as low as coverage allows -- for collection,
  drop the turns and keep the straight lines (map attempt 2's list does). The lines' lateral speed is then what
  a correction has to undo.
- [ ] **Map attempt 2's stills with speed written and `--rolling-shutter --rolling-shutter-readout 68.1`,** against
  the run without: inliers, residuals, and the solve where that one is bad.
- [ ] **Where a pose sits in time, from orientation:** a finer lag scan of solved orientation against the
  FC attitude on a flight with steady turning (existing data; the priors do not constrain orientation).
- [ ] **Which observations survive, on synthetic tracks** (coordinator#966): projected with per-row poses and
  distortion beyond OpenSfM's model, fed to OpenSfM without images; whether survivors draw toward the
  frame centre as each knob is turned up, and how the two interact.
- [ ] **Motion blur is a separate limit on lateral speed.** If the readout's shear is sharp and reversible, the
  survey could fly well above 3 m/s; blur over the exposure would then set the limit.
- [ ] **Line straightness analysis on close-orbit house images.** Select close-orbit images from 02-21 with prominent architectural edges (house walls, window frames, gutters). Rectify for lens distortion (DJI EXIF provides camera model). Run a line segment detector (LSD) on rectified images. Measure deviation of detected segments from best-fit straight lines. Check for:
  - **Systematic shear** (forward-flight RS): vertical lines lean consistently, and the lean direction rotates with flight heading across images.
  - **Periodic waviness** (vibration jello): sinusoidal deviation from straight, periodic at a frequency related to prop RPM / readout time.
  - Quantify residual magnitudes: if sub-pixel, RS distortion doesn't matter at this GSD.
- [ ] **Reprocess house-2 with `--rolling-shutter` enabled.** Compare reconstruction metrics (reprojection error, GPS ce90, track length, displacement stats) to the house-2 baseline. If RS correction improves metrics, that's evidence RS was present and correctable. If no improvement, RS is not a limiting factor for DJI imagery at these speeds.
- [ ] **Compare images with different flight headings.** If detected line "lean" rotates with heading, that confirms forward-flight RS shear (vs a fixed optical aberration). Grid images from N-S and E-W passes are ideal for this.
- [ ] **Establish quantitative baseline** for "how much RS distortion exists in imagery that already produced usable photogrammetry." This baseline informs expectations for the Rekon array at 3-5 m/s with similar sensors.

---

## Planned next steps

Prioritized checklist. Details and rationale in Open issues above.

- [x] Evaluate house-2 (looser lasso). Result: best so far, usable except north wall.
- [x] **(a) Wider boundary** (uncrop). Result: worse on every metric.
- [x] **(b) Spot-check** problem images for focus/blur/exposure. **Done.** Autofocus locks on treetops; ground features soft. Snow + diffuse lighting on 02-16 explain its superior matching. Three distinct failure modes by area (SE, NW, NE). See Learnings.
- [ ] **(c) texturing-data-term: area** run (Twig texture)
- [ ] **(e/g) Cleaner image set** -- exclude bad images or raise resection_min_inliers (North wall geometry, Reconstruction quality). Exclusion run done (`-prune0009-0020`); threshold run `-prune-min40` done (Weak resections on ODM 3.6.2). Its connected core is the baseline geography (`mapping-sim/baselines/bond-2026-02-21-house-2-min40-core/`); the core-only dense run `-prune-min40-core` is done (experiments log).
- [ ] **Anchored localization of hard frames** -- place rejected canopy and wall frames against a fixed, gated reconstruction by pose-guided matching (Processing, see open issue)
- [ ] **Post-crash recovery:** replace blades, buy spares, calibration check flight (Immediate)
- [ ] **Short close-orbit-only test flight** as first post-crash mission -- tests camera/gimbal health and produces useful comparison data (Immediate / Collection)
- [ ] **Establish barometric equilibration protocol** for future flights (Collection)
- [ ] **Future flight: static focus at ground distance**, investigate DJI/DroneLink focus lock and repeatable focus-setting workflow (focus peaking, magnification). Eyeballed focus at ~2/3 of range was sharpest at 25 m but is not repeatable. (Collection)
- [ ] **Downsample existing 02-21 images by 2x** and reprocess -- isolates resolution effect from parallax effect, no flight needed (Diagnostic)
- [ ] **Future flight: higher altitude + higher overlap** to test nearfield parallax theory; compare to downsample result to isolate parallax contribution (Collection)
- [ ] **Shutter speed analysis:** calculate minimum shutter for acceptable blur at planned speed/altitude/GSD; consider whether intentional slow shutter for nearfield suppression is viable (Collection)
- [ ] **Feature height analysis** between 02-16 and 02-21 runs (requires preserved opensfm/ dirs) (Diagnostic)
- [ ] **Raise `min_track_length`** to 4-5 in OpenSfM config -- cheapest test of nearfield parallax theory (Processing, config-only)
- [ ] **DEM-guided feature masking prototype** using USGS 3DEP or state lidar (Processing)
- [ ] **Image pair alignment viewer** debug tool (Tooling)
- [ ] **Geometric priors in bundle adjustment** -- DEM ground prior, SketchUp shape prior, bootstrapped reconstruction prior (Research / OpenSfM modification)
- [ ] **Rolling shutter line-straightness analysis** on existing DJI close-orbit imagery -- no flight needed (Diagnostic, see RS open issue above)
- [ ] **Reprocess house-2 with `--rolling-shutter`** enabled and compare metrics (Diagnostic / Processing)
- [ ] **Rekon 10 two-pod house orbit** -- first multi-camera capture test using 2 equipped arms (4 cameras). Fly the house close-orbit route adapted for ArduPilot. Assess: image quality, vibration artifacts (line straightness analysis), RS distortion, multi-camera overlap utility. Compare directly to DJI close-orbit results. Also serves as first integration test for PPS timing chain, chrony sync, and libcamera capture pipeline. (Collection / Integration test)
- [ ] **Assess nearfield parallax with synchronized multi-camera capture** -- the nearfield parallax theory, track-length filtering, and feature-contrast hypotheses (see Reconstruction quality open issue) were all developed for single-camera sequential imagery. The Rekon's synchronized 8-camera array with ~4-5 inch intra-pod baselines and microsecond temporal alignment creates a qualitatively different matching environment. The Rekon house-orbit experiment should specifically assess whether nearfield features that are problematic in DJI sequential captures become reliable matches in synchronized multi-camera captures. (Diagnostic, cross-ref Reconstruction quality theories and [arm-pods.md](../docs/rekon10/arm-pods.md) temporal advantage section)
- [ ] Backfill 02-21 imageset docs (tiles#343)
- [ ] Backfill uncrop map doc and run data collection scripts (deferred)

---

## Summary comparison table (run records)

Run `polisher/.venv/bin/python polisher/facts/collect_odm_run_record.py` on each map dir (e.g. `/mnt/d/odm-maps/bond_ave-2026-02-16`, `.../bond_ave-2026-02-21-house`, `.../bond_ave-2026-02-21-house-2`) and paste the full output into each map doc. Then aggregate key metrics below for quick comparison across runs.

| Map | Area (m2) | Capture window | Total time | GSD (cm/px) | Reconstructed shots | Reproj. error (px) | GPS ce90 | Avg track len |
|-----|-----------|-----------------|------------|-------------|---------------------|--------------------|----------|---------------|
| [odm-maps-bond_ave-2026-02-16](https://github.com/symmatree/fables/blob/main/Datasets/odm-maps-bond_ave-2026-02-16/odm-maps-bond_ave-2026-02-16.md) | 15927 | 12:53-13:24 | 56m 2s | 1.09 | 379/380 | 1.47 | 0.70 | 5.14 |
| [odm-maps-bond_ave-2026-02-21-house](https://github.com/symmatree/fables/blob/main/Datasets/odm-maps-bond_ave-2026-02-21-house/odm-maps-bond_ave-2026-02-21-house.md) | 13887 | 12:10-12:30 | 51m 40s | 0.95 | 379/446 | 1.07 | 1.43 | 3.61 |
| [odm-maps-bond_ave-2026-02-21-house-2](https://github.com/symmatree/fables/blob/main/Datasets/odm-maps-bond_ave-2026-02-21-house-2/odm-maps-bond_ave-2026-02-21-house-2.md) | 14959 | 12:10-12:30 | 1h 8m 14s | 0.93 | 400/446 | 0.86 | 1.57 | ? |
| [odm-maps-bond_ave-2026-02-21-uncrop](https://github.com/symmatree/fables/tree/main/Datasets/odm-maps-bond_ave-2026-02-21-uncrop) | 13947 | 12:10-12:30 | 1h 5m 56s | 0.92 | 392/446 | -- | 2.43 | 3.35 |

*Filled from ODM run records. Uncrop reprojection error not available in stats output. House-2 track length not yet extracted. See each map doc for full run-record tables. Track length now tracked as a key metric -- longer tracks correlate with better reconstruction quality (see nearfield parallax theory).*

---

## Learnings

*Detailed observations and supporting data. See Conclusions for high-level takeaways and Open issues for current theories and next steps.*

- Tight crop around the house caused degenerate geometry where the box cut off the spa.
- house-2 is the best result so far -- much better than 02-16. The house itself is basically usable except for the north wall.
- house-2 changed **two things** vs house: looser boundary **and** min_num_features: 30000 (vs default 10000). Both intentional, but the min_num_features change wasn't noted in the doc until the run records were compared. The extra features gave 3x more detected features/image, 2.6x more initial points (563k vs 214k), and recovered 21 dropped shots (400 vs 379 reconstructed). We don't yet know which change contributed more.
- Both 02-21 runs also changed multiple settings vs 02-16: feature-quality ultra, pc-quality high, use-3dmesh true, in addition to the close-orbit images. These were deliberate quality improvements and we're keeping them, but it means the improvement from 02-16 to house/house-2 reflects many changes at once.
- The house-2 boundary is tighter than the outermost camera positions, but this turns out **not** to be the primary bottleneck. The uncrop run removed the boundary entirely (auto_boundary with a 179x182 m extent vs house-2's 84x84 m) and performed worse: fewer reconstructed shots (392 vs 400), worse GPS (ce90 2.43 vs 1.57), and images that were well-placed in house-2 became wildly displaced. House-2's manual boundary may actually be near-optimal: wide enough to include useful context around the house, narrow enough to exclude distant noise (trees, roads, property edges) that destabilizes bundle adjustment.
- Higher quality settings (feature-quality ultra, pc-quality high, use-3dmesh) are being kept, but comparing house to 02-16 suggests they didn't produce a better reconstruction on their own: house ended up with the same 379 reconstructed shots (from 66 more inputs), similar point count (198k vs 192k), worse track length (3.61 vs 5.14), and worse GPS residuals (ce90 1.43 vs 0.70). Only reprojection error improved (1.07 vs 1.47 px). The tight boundary likely ate whatever gains the quality settings provided. The real reconstruction jump came in house-2, from min_num_features + boundary.
- The problematic wall is the **north** wall (not eastern as originally noted): corner geometry ~2m off from actual, twigs projected onto texture.
- Camera positions: some bad poses on the north side were outside the boundary even in house-2. The uncrop run (auto_boundary, no manual clip) included all camera positions with a boundary 4x larger than house-2's, but the result was **worse**, not better. The problem is not simply that cameras were excluded.
- 02-16 had tree textures projected onto house on **all** sides -- not just one wall. 02-21 runs improved this substantially; the close-orbit images (within the tree line) may have helped.
- Tree texture projection is a **texturing** issue, not point classification: the geometry/point cloud is fine, but ODM's texture selection picks pixels where twigs are between camera and wall surface.
- Close-orbit was a deliberate attempt to provide wall imagery from within the tree line so ODM would prefer those images over grid images shot through branches. Included in both 02-21 runs.
- 02-21 flight had autofocus changed mid-flight (tap-to-focus enabled, manually picked spots) and auto exposure with sunny white balance in strong directional light. See [imagesets-bond_ave-2026-02-21-flight](https://github.com/symmatree/fables/blob/main/Datasets/imagesets-bond_ave-2026-02-21-flight.md).
- Dropped shots: 02-16 lost 1/380; house lost 67/446 (15%); house-2 lost 46/446 (10%); **uncrop lost 54/446 (12%)** -- more than house-2 despite having no boundary constraint. Spatial analysis of dropped images (see `dropped-images.md` and `reconstruction_status.png` in each map doc directory):
  - Drops cluster heavily in the **northwest** quadrant: house 37/67 NW, house-2 28/46 NW. Western and northern grid edges are most affected.
  - **None of the close-orbit images were dropped outright** in any run. The drops are all grid/orbit edge images.
  - A cluster of dropped images in the mid-northeast in house-2 sits **directly over the problem north wall**. These are likely the images that would have constrained the reconstruction of that wall.
  - Exposure settings on dropped images are all normal (1/640-1/1000, ISO 100-110, f/1.7). This is a matching problem, not an image quality problem.
  - house-2 recovered 21 images vs house, mostly in NW (37->28) and NE (12->4).
  - The uncrop run dropped **more** images than house-2 despite no boundary. This disproves the theory that boundary clipping is the sole cause of dropped images. The wider reconstruction context likely introduces ambiguous matches that cause different images to fail.

[odm-maps-bond_ave-2026-02-21-house reconstruction status](https://github.com/symmatree/fables/blob/main/Datasets/odm-maps-bond_ave-2026-02-21-house/reconstruction_status.png)
[odm-maps-bond_ave-2026-02-21-house-2 reconstruction status](https://github.com/symmatree/fables/blob/main/Datasets/odm-maps-bond_ave-2026-02-21-house-2/reconstruction_status.png)

- GPS errors are ~2x worse in 02-21 runs (ce90 1.4-1.6) vs 02-16 (0.70). Likely a symptom of dropped shots and boundary constraints distorting bundle adjustment, not an independent collection problem.
- Reprojection error improved across runs: 02-16 1.47 px -> house 1.07 px -> house-2 0.86 px. house-2's lowest error is consistent with it being the best visual result.
- **Per-shot GPS displacement analysis** (EXIF GPS position vs bundle-adjusted reconstructed position -- not inter-image delta; via `analyze_odm_reconstruction.py`):
  - **02-16:** median 0.52 m, mean 0.65 m, max 3.25 m. 54 shots >1 m, 5 >2 m, 1 >3 m. Well-constrained baseline.
  - **house:** median 0.61 m, mean 1.01 m, max 20.3 m. 75 shots >1 m, 26 >2 m, 11 >3 m. Top displacements (up to 20 m) all cluster on the **eastern edge** (~lon -80.041), even though no images were outright dropped there. These images are placed essentially at random and are net-negative.
  - **house-2:** median 0.85 m, mean 1.13 m, max 22.0 m. **158 shots >1 m** (vs 75 in house), 19 >2 m, 10 >3 m. DJI_0820 and DJI_0821, which were dropped in house but recovered in house-2, have 14-18 m displacements near the north wall (lat 40.5327). These recovered images are almost certainly pulling the north wall reconstruction off rather than helping it.
  - **uncrop:** median 1.03 m, mean 1.81 m, max 38.0 m. **209 shots >1 m**, 55 >2 m, 24 >3 m. Substantially worse than every other run. Images that were well-placed in house/house-2 (e.g. DJI_0901: 0.3 m in house, 1.0 m in house-2) exploded to 14-38 m displacements. The wider reconstruction actively destabilized previously well-anchored images.
  - **Trend across runs:** displacement quality degrades as boundary gets wider: 02-16 (no boundary, small input set) > house (tight) > house-2 (loose) > uncrop (auto/huge). The exception is visual quality, where house-2 looks best despite worse displacement stats than house. This suggests a "sweet spot" for boundary size.
  - **High displacement count is a warning sign** independent of dropped images: images that survive reconstruction but are placed 5-20 m from their GPS position with only a handful of inlier matches are effectively noise. The low resection_min_inliers (10) lets them in.
- **Grid flight pattern (02-21-grid):** The 332-image grid imageset is a crosshatch: two lawnmower passes at 90 degrees, flown back-to-back with no landing in between. DJI filename numbering wraps (0702->0999 then 0001->0034) because the memory card folder rolled over mid-flight.
  - **Pass 1 (N-S rows):** 12 segments, 164 images, DJI_0702 to DJI_0865, 12:14:23-12:21:51. Rows run roughly north-south with east-west transits.
  - **Pass 2 (E-W rows):** 9 segments, 167 images, DJI_0866 to DJI_0034, 12:22:00-12:28:51. Rows run roughly east-west with north-south transits.
  - Each row has ~14-19 images at ~2s intervals. Turn-arounds are ~9-11s gaps.
  - **SE problem images come from both passes:** 9 from Pass 1 (segments 7-11, the easternmost N-S rows at their southern ends) and 12 from Pass 2 (segments 12-17, the southernmost E-W rows at their eastern ends). The problem is spatial (SE corner terrain), not pass-specific or temporal.
- **Spot-check of problem images (SE, NW, NE):** SE images (DJI_0806, 0902, 0841, 0860, 0901, 0862, 0937, 0904) all look broadly similar: dominated by black/white trees with strong directional lighting. Some have decent ground features (downed logs, etc.) but twigs are clearly the dominant attractors. NE/north-wall images (0817-0822, orbit 0043/0044) have plenty of good human-made features (structures, rooflines) that should match well. **Key finding: focus is consistently on the treetops, not the ground.** Autofocus picks the highest-frequency signal in the frame (twigs), leaving ground features slightly soft. One orbit shot (0044 area) shows possible extra blur in the top-right corner, possibly lens contamination. This is a systematic technical fault that degrades ground-feature matching everywhere, but is worst in tree-dominated areas where the ground is the only useful match target. Lighting was strong side-light (winter sun, lowering): trees almost white on sunny side, very dark on shadow side. Collection was centered on solar noon (12:14-12:28 EST, solar noon ~12:20 at 80W), but Feb 21 at lat 40.5N gives only ~39-degree solar elevation -- enough for tree-length shadows. Shadow movement over the 14-minute window is negligible (~0.5 deg). Since the camera looks down, the illumination pattern is the same regardless of flight direction (rotation-invariant features), so this does not specifically hurt cross-pass matching. The harder matching problem is intra-pass: adjacent parallel rows have lateral parallax across the shadow boundary.
- **Snow cover and diffuse lighting may be the key variables.** 02-16 matched 379/380 images (median displacement 0.52 m) in exactly the same area with the same flight plan and similar solar angle -- but had snow on the ground and was a cloudy, less windy day (diffuse lighting, no harsh shadows). By 02-21 a sharp thaw left bare leaf-litter under direct sun with strong directional shadows. Two compounding differences: (1) snow provides high-contrast, distinctive ground features visible through bare canopy, while leaf-litter is uniform low-contrast brown; (2) diffuse lighting eliminates the shadow-boundary parallax problem entirely. The SE corner problem may not be "too far into the woods" (02-16 disproves that) but "too far into the woods **without reliable ground features and under harsh lighting**."
- **Turnaround fragility analysis (house-2):** Images at row endpoints (first/last 2 images per segment) drop at 4x the rate of mid-segment images (31% vs 7.7%). But the effect is strongly spatial:
  - **NW turnarounds: 67% dropped** (16/24), NW mid-seg: 17% dropped. Worst quadrant by far for drops.
  - **SW turnarounds: 35% dropped** (7/20), SW mid-seg: 7%.
  - **NE turnarounds: 5% dropped**, avg disp 2.18 m. NE mid-seg: 5%, avg disp 0.92 m.
  - **SE turnarounds: 10% dropped**, avg disp 2.29 m, 5 >2m. **SE mid-seg: only 2% dropped, but 18 out of ~65 reconstructed (28%) have >2m displacement.** SE is a displacement problem, not a drop problem.
  - DroneLink warned about gimbal movement limits during turns, which may contribute to NW/SW drop rates. But SE's problem is that images get reconstructed with bad positions -- they pass the low resection_min_inliers threshold but lack enough reliable matches for accurate placement.
  - **Key distinction: NW = drops (terrain + turnarounds), SE = displacement (terrain matchability).**
- **Ground elevation under problem clusters (from uncrop DSM):**
  - **SE:** Ground drops 15-26 m below house level (301-312 m vs 327 m). AGL is 42-52 m instead of the intended ~25 m -- nearly double, degrading GSD and worsening the autofocus-on-treetops problem (focus locked at ~25 m, ground at 42-52 m).
  - **NW:** Essentially flat where DEM coverage exists (326-327 m, within 1 m of house). Most NW problem images are outside the DEM entirely (flight perimeter). NW drops are an edge-of-coverage / turnaround issue, not terrain-elevation driven.
  - **NE (north wall):** Level ground, all within 1-2 m of house elevation, AGL ~27 m. The north wall problem is NOT caused by terrain drop or increased distance. DJI_0858 is an outlier (316 m, +11 m drop) but it sits further south near the slope.
- **SE corner problem images (for manual review):** Cross-referencing displacement and drop status across house, house-2, and uncrop identifies images that are persistently problematic in the SE quadrant. Many images (0901, 0862, 0866, etc.) are well-placed in house/house-2 but have 14-38 m displacements in uncrop, confirming the wider reconstruction destabilizes them. DJI_0806 is dropped in all three runs. Source imageset: `2026-02-21-grid`.

| Image | house | house-2 | uncrop | Notes |
|-------|-------|---------|--------|-------|
| [DJI_0902](file://///raconteur/datasets/imagesets/bond_ave/2026-02-21-grid/DJI_0902.JPG) | 0.8 m | 14.7 m | **38.0 m** | Worst total displacement |
| [DJI_0841](file://///raconteur/datasets/imagesets/bond_ave/2026-02-21-grid/DJI_0841.JPG) | 0.9 m | **22.0 m** | 10.4 m | Severe in house-2 |
| [DJI_0806](file://///raconteur/datasets/imagesets/bond_ave/2026-02-21-grid/DJI_0806.JPG) | DROPPED | DROPPED | DROPPED | **Dropped in all 3 runs** |
| [DJI_0904](file://///raconteur/datasets/imagesets/bond_ave/2026-02-21-grid/DJI_0904.JPG) | DROPPED | 9.1 m | DROPPED | Dropped in 2/3 runs |
| [DJI_0860](file://///raconteur/datasets/imagesets/bond_ave/2026-02-21-grid/DJI_0860.JPG) | **20.1 m** | 1.7 m | 6.3 m | Wildly unstable across runs |
| [DJI_0901](file://///raconteur/datasets/imagesets/bond_ave/2026-02-21-grid/DJI_0901.JPG) | 0.3 m | 1.0 m | **24.1 m** | Fine in house/house-2, terrible in uncrop |
| [DJI_0862](file://///raconteur/datasets/imagesets/bond_ave/2026-02-21-grid/DJI_0862.JPG) | 0.5 m | 1.2 m | **23.4 m** | Same pattern as 0901 |
| [DJI_0937](file://///raconteur/datasets/imagesets/bond_ave/2026-02-21-grid/DJI_0937.JPG) | **16.8 m** | 0.9 m | 6.1 m | Bad in house only |
| [DJI_0866](file://///raconteur/datasets/imagesets/bond_ave/2026-02-21-grid/DJI_0866.JPG) | 0.5 m | 0.6 m | **21.5 m** | Bad only in uncrop |
| [DJI_0807](file://///raconteur/datasets/imagesets/bond_ave/2026-02-21-grid/DJI_0807.JPG) | 1.0 m | DROPPED | DROPPED | Dropped in 2/3 runs |

- **NW corner problem images (for manual review):** The NW quadrant has the highest drop rate of any area (67% of turnaround images, 17% mid-segment in house-2). All 15 worst images are dropped in all 3 runs. Mix of turnaround and mid-segment positions. All from `2026-02-21-grid`. Pass 1 images are from the first few N-S rows (westernmost); Pass 2 images are from the last few E-W rows (northernmost).

| Image | house | house-2 | uncrop | Pos | Notes |
|-------|-------|---------|--------|-----|-------|
| [DJI_0703](file://///raconteur/datasets/imagesets/bond_ave/2026-02-21-grid/DJI_0703.JPG) | DROPPED | DROPPED | DROPPED | turn | Pass 1, first N-S row |
| [DJI_0704](file://///raconteur/datasets/imagesets/bond_ave/2026-02-21-grid/DJI_0704.JPG) | DROPPED | DROPPED | DROPPED | turn | Pass 1, first N-S row |
| [DJI_0705](file://///raconteur/datasets/imagesets/bond_ave/2026-02-21-grid/DJI_0705.JPG) | DROPPED | DROPPED | DROPPED | turn | Pass 1, first N-S row |
| [DJI_0706](file://///raconteur/datasets/imagesets/bond_ave/2026-02-21-grid/DJI_0706.JPG) | DROPPED | DROPPED | DROPPED | turn | Pass 1, 2nd N-S row start |
| [DJI_0713](file://///raconteur/datasets/imagesets/bond_ave/2026-02-21-grid/DJI_0713.JPG) | DROPPED | DROPPED | DROPPED | mid | Pass 1, 2nd N-S row |
| [DJI_0731](file://///raconteur/datasets/imagesets/bond_ave/2026-02-21-grid/DJI_0731.JPG) | DROPPED | DROPPED | DROPPED | mid | Pass 1, 3rd N-S row |
| [DJI_0732](file://///raconteur/datasets/imagesets/bond_ave/2026-02-21-grid/DJI_0732.JPG) | DROPPED | DROPPED | DROPPED | mid | Pass 1, 3rd N-S row |
| [DJI_0733](file://///raconteur/datasets/imagesets/bond_ave/2026-02-21-grid/DJI_0733.JPG) | DROPPED | DROPPED | DROPPED | turn | Pass 1, 3rd N-S row end |
| [DJI_0991](file://///raconteur/datasets/imagesets/bond_ave/2026-02-21-grid/DJI_0991.JPG) | DROPPED | DROPPED | DROPPED | mid | Pass 2, 2nd-to-last E-W row |
| [DJI_0992](file://///raconteur/datasets/imagesets/bond_ave/2026-02-21-grid/DJI_0992.JPG) | DROPPED | DROPPED | DROPPED | turn | Pass 2, 2nd-to-last E-W row |
| [DJI_0995](file://///raconteur/datasets/imagesets/bond_ave/2026-02-21-grid/DJI_0995.JPG) | DROPPED | DROPPED | DROPPED | turn | Pass 2, 2nd-to-last E-W row |
| [DJI_0996](file://///raconteur/datasets/imagesets/bond_ave/2026-02-21-grid/DJI_0996.JPG) | DROPPED | DROPPED | DROPPED | mid | Pass 2, 2nd-to-last E-W row |
| [DJI_0997](file://///raconteur/datasets/imagesets/bond_ave/2026-02-21-grid/DJI_0997.JPG) | DROPPED | DROPPED | DROPPED | mid | Pass 2, 2nd-to-last E-W row |
| [DJI_0031](file://///raconteur/datasets/imagesets/bond_ave/2026-02-21-grid/DJI_0031.JPG) | DROPPED | DROPPED | DROPPED | mid | Pass 2, last E-W row |
| [DJI_0033](file://///raconteur/datasets/imagesets/bond_ave/2026-02-21-grid/DJI_0033.JPG) | DROPPED | DROPPED | DROPPED | turn | Pass 2, last E-W row end |

- **NE / north-wall problem images (for manual review):** The NE quadrant near the north wall has a mix of drops and high-displacement survivors. DJI_0817-0822 are consecutive grid images from the same N-S row cluster running right over the north side of the house (lat ~40.5325-40.5328, lon ~-80.0415). DJI_0820/0821 are the known high-displacement images previously identified as likely pulling the north wall corner off.

| Image                                                                                     | house      | house-2    | uncrop     | Pos  | Notes                            |
| ----------------------------------------------------------------------------------------- | ---------- | ---------- | ---------- | ---- | -------------------------------- |
| [DJI_0817](file://///raconteur/datasets/imagesets/bond_ave/2026-02-21-grid/DJI_0817.JPG)  | DROPPED    | DROPPED    | DROPPED    | mid  | **Dropped all 3 runs**           |
| [DJI_0822](file://///raconteur/datasets/imagesets/bond_ave/2026-02-21-grid/DJI_0822.JPG)  | DROPPED    | DROPPED    | DROPPED    | turn | **Dropped all 3 runs**           |
| [DJI_0819](file://///raconteur/datasets/imagesets/bond_ave/2026-02-21-grid/DJI_0819.JPG)  | DROPPED    | 5.0 m      | DROPPED    | mid  | Dropped 2/3                      |
| [DJI_0818](file://///raconteur/datasets/imagesets/bond_ave/2026-02-21-grid/DJI_0818.JPG)  | 2.2 m      | DROPPED    | DROPPED    | mid  | Dropped 2/3                      |
| [DJI_0820](file://///raconteur/datasets/imagesets/bond_ave/2026-02-21-grid/DJI_0820.JPG)  | DROPPED    | **14.8 m** | **26.2 m** | turn | Known north-wall puller          |
| [DJI_0821](file://///raconteur/datasets/imagesets/bond_ave/2026-02-21-grid/DJI_0821.JPG)  | DROPPED    | **18.5 m** | **22.0 m** | turn | Known north-wall puller          |
| [DJI_0981](file://///raconteur/datasets/imagesets/bond_ave/2026-02-21-grid/DJI_0981.JPG)  | DROPPED    | DROPPED    | 2.3 m      | mid  | Dropped 2/3                      |
| [DJI_0014](file://///raconteur/datasets/imagesets/bond_ave/2026-02-21-grid/DJI_0014.JPG)  | DROPPED    | 0.5 m      | **11.2 m** | turn | Stable in house-2, bad in uncrop |
| [DJI_0021](file://///raconteur/datasets/imagesets/bond_ave/2026-02-21-grid/DJI_0021.JPG)  | DROPPED    | 1.6 m      | 2.7 m      | mid  |                                  |
| [DJI_0858](file://///raconteur/datasets/imagesets/bond_ave/2026-02-21-grid/DJI_0858.JPG)  | 7.7 m      | 2.6 m      | 4.4 m      | mid  | High displacement in all runs    |
| [DJI_0824](file://///raconteur/datasets/imagesets/bond_ave/2026-02-21-grid/DJI_0824.JPG)  | **13.3 m** | 0.3 m      | 0.3 m      | mid  | Bad in house only                |
| [DJI_0044](file://///raconteur/datasets/imagesets/bond_ave/2026-02-21-orbit/DJI_0044.JPG) | 1.0 m      | 1.9 m      | 2.6 m      |      | Orbit image                      |
| [DJI_0043](file://///raconteur/datasets/imagesets/bond_ave/2026-02-21-orbit/DJI_0043.JPG) | 0.9 m      | 1.7 m      | 2.5 m      |      | Orbit image                      |

- **"Area" in the summary table is reconstructed camera footprint**, not boundary area. It measures the ground coverage of successfully reconstructed cameras from OpenSfM's `processing_statistics.area`. This is why uncrop (13947 m2) < house-2 (14959 m2) despite uncrop's boundary being 4x larger: uncrop reconstructed fewer cameras and covered less ground. See `boundary_comparison.png` in the uncrop map directory for a visual overlay of all boundaries.
- **auto_boundary behavior:** With `auto_boundary: true` and `auto_boundary_distance: 0`, ODM derives the boundary from the point cloud density, not from camera positions. The resulting polygon is a complex multipolygon (with holes for sparse areas) covering the full ~180x180 m flight area. This is dramatically larger than the ~84x84 m manual house-2 boundary. The `crop: 3` default trims 3 m from the output but does not meaningfully constrain reconstruction.
- 02-16 driveway area "soft" in DEM -- possible focus or motion blur in originals?

---

## ODM/OpenSfM stack: parameter reachability

*Which flags we want actually exist, and at what level of the stack are they accessible?*

### Stack layers

1. **WebODM UI** -- web form, passes JSON options to NodeODM. Limited to what WebODM recognizes. Good for quick standard runs; insufficient for our experiments.
2. **ODM CLI** (`docker run opendronemap/odm`) -- all documented flags at docs.opendronemap.org/arguments/. This is where most useful parameters live.
3. **OpenSfM config.yaml** (manual edit between stages) -- the full OpenSfM config at `opensfm/config.yaml` inside the ODM output directory. Hundreds of parameters. Workflow: run `--end-with opensfm`, edit config, then `--rerun-from opensfm`.
4. **OpenSfM source code** -- forking required. Only needed for adding entirely new cost functions (e.g. geometric priors in bundle adjustment).

### Parameter audit

| What we want | Parameter | Default | Layer | Notes |
|---|---|---|---|---|
| Minimum track length | `min_track_length` | 2 | **OpenSfM config** | Exists. Want to test 4-5. Not exposed in ODM CLI. |
| Resection min inliers | `resection_min_inliers` | 10 | **OpenSfM config** | Exists. Want to test 50-100. Not exposed in ODM CLI. |
| Texturing data term | `--texturing-data-term` | gmi | **ODM CLI** | Exists. Want to test `area`. |
| Preserve opensfm/ dir | `--optimize-disk-space` | False | **ODM CLI** | Off by default = opensfm/ is preserved. Verify WebODM default. |
| Align to prior DEM/cloud | `--align` | None | **ODM CLI** | Exists since ODM 3.0.2. Takes GeoTIFF DEM or LAS/LAZ. Aligns reconstruction post-hoc. Directly supports Level 4 (multi-temporal). |
| Reuse camera calibration | `--cameras` | None | **ODM CLI** | Path to cameras.json from a previous run. Useful for post-crash consistency check and cross-run stability. |
| Feature type | `--feature-type` | dspsift | **ODM CLI** | Options: akaze, dspsift, hahog, orb, sift. Could experiment. |
| GPS accuracy / prior weight | `--gps-accuracy` | 3 | **ODM CLI** | Sets DOP in meters. Lower = tighter GPS constraint in BA. |
| Matching strictness | `robust_matching_min_match` | 20 | **OpenSfM config** | Min pairwise matches to accept a pair. Could raise. |
| Lowes ratio test | `lowes_ratio` | 0.8 | **OpenSfM config** | Lower = stricter matching. Could tighten to 0.7. |
| BA outlier filtering | `bundle_outlier_filtering_type` | FIXED | **OpenSfM config** | Could try AUTO (data-driven threshold). |
| BA outlier threshold | `bundle_outlier_fixed_threshold` | 0.006 | **OpenSfM config** | Tightening this rejects more outlier projections. |
| Feature process size | `feature_process_size` | 2048 | **OpenSfM config** | Image resize during feature extraction. Raising = more features at finer scale but slower. |
| Triangulation min ray angle | `triangulation_min_ray_angle` | 1.0 | **OpenSfM config** | Min angle between views (degrees). Raising rejects shallow-angle triangulations. |
| Geometric priors in BA | (does not exist) | -- | **OpenSfM fork** | Would require adding custom Ceres cost functions. |
| DEM-guided feature masking | (does not exist) | -- | **Pre-processing script** | External to ODM. Mask images before feeding to pipeline. |

### Key discoveries

- **`--align` is already built into ODM** but is limited to post-hoc rigid transformation (ICP-like) of an independently completed reconstruction to a reference. Useful for multi-temporal *coordinate alignment* (Level 4 absolute positioning), but does NOT help when new images can't independently reconstruct (e.g. leafed-in canopy). For that case, frozen-skeleton localization (asymmetric BA with fixed prior points) is needed, which requires OpenSfM modification. Time-SIFT (shared SfM block across epochs) is a middle ground but treats all images equally.
- **`--cameras` lets us reuse calibration.** Important for post-crash verification and for ensuring consistency across runs.
- **The config-edit workflow is explicitly supported.** `--end-with opensfm` + edit config + `--rerun-from opensfm` is the documented approach for parameters not exposed in ODM CLI.
- **We do NOT need to leave WebODM entirely.** For standard runs, WebODM is fine. For experimental runs with custom OpenSfM config, we need ODM CLI (via Docker). The two can coexist.
- **Forking OpenSfM is only needed for geometric priors in BA** (the Ceres cost function changes). Everything else -- min_track_length, resection_min_inliers, texturing-data-term, align, cameras, matching params -- is reachable without forking. Placing new cameras against a fixed reconstruction does not need a fork either; it can be a separate pass whose output is added to `reconstruction.json` (see Anchored localization).
- **`--rerun-from opensfm` deletes `opensfm/`.** In ODM 3.6.2 the opensfm stage calls `OSFMContext.setup(..., rerun=self.rerun())`, which removes the project directory when rerun is set, so an edited `config.yaml` is lost.
- **ODM skips each OpenSfM step whose output exists.** Setup (which writes `config.yaml`) is skipped if `image_list.txt` exists, and features if `features/` exists. Matches are skipped if `matches/` exists, `create_tracks` if `tracks.csv` exists, and `reconstruct` if `reconstruction.json` exists (`opendm/osfm.py`).

### Practical workflow for experiments

1. Run ODM to the end of OpenSfM or further, keeping `opensfm/`.
2. For a config or match change: make a new run directory and copy in `images/`, `images.json`, and `opensfm/{exif, features, image_list.txt, camera_models.json, reference_lla.json, camera_mappings.npz, config.yaml}`. Fix the paths in `image_list.txt`. Edit `config.yaml`, and copy `matches/`, filtered if needed. Do not copy `options.json`, `tracks.csv`, `reconstruction.json`, or anything downstream.
3. Run ODM on the new directory without `--rerun-from`. It skips setup, features and matches, and recomputes tracks, the reconstruction and everything after. `-prune-min40` was made this way; its log confirms the skips and the edited `config.yaml` survives.
4. These runs go to the cluster (tiles `mapping-sim-imageset` WorkflowTemplate on lancer), not Docker on a shared host.

---

## Link to Deliverable 3 (data capture)

The inventory of "data we need" and concrete implementation steps (ODM run record script, imageset mission params, optional image-quality script) are tracked in the tiles repo: **https://github.com/symmatree/tiles/issues/343**
