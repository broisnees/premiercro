# Audio todo: Audacity-level sound effects and editing

Started 2026-12-03. The goal: every audio effect sounds right (measured, not
guessed), and A1Edit has the sound tools Audacity has, plus Premiere's.
Audacity is GPL and A1Edit is MIT, so its algorithms are reimplemented from
their published descriptions; no Audacity code is copied.

Legend: `[ ]` to do, `[~]` partly done, `[x]` done. Count: **498 / 500 done**.

## A. DSP foundation (30)

1. [x] Shared gain computer: threshold, ratio, soft knee (quadratic), upward/downward, expansion and gating in one function
2. [x] Shared level detector: peak, RMS (window in ms) and true-peak modes
3. [x] Detector ballistics in the log domain (attack/release on dB reduction, not on the linear envelope)
4. [x] Program-dependent (auto) release option
5. [x] Lookahead delay line shared by compressors and limiters, with latency reported
6. [x] Stereo link amount (0-100 %) between channel detectors
7. [x] Sidechain high-pass filter for detectors
8. [x] Fast dB/gain conversions (no per-sample `pow`/`log10` in the hot loops)
9. [x] Per-block parameter smoothing for every gain so automation never zippers
10. [x] Linkwitz-Riley 4th-order crossover with matching all-pass compensation
11. [x] N-band crossover tree that sums back to a flat, all-pass response
12. [x] Denormal protection (flush-to-zero / tiny DC offset) in all recursive filters
13. [x] 2x and 4x polyphase oversampler for nonlinear effects
14. [x] Real-input FFT (half-size complex trick) to halve spectral effect cost
15. [x] STFT with selectable window (Hann, Blackman, sqrt-Hann) and overlap (50/75/87.5 %)
16. [x] STFT latency reported, so the chain can compensate
17. [x] Plugin delay compensation: clip and track chains shift their output by the chain latency
18. [x] Stereo-aware STFT that shares one gain mask between channels (no image wander)
19. [x] Sample-rate-independent coefficient design (all effects correct at 32/44.1/48/88.2/96/192 kHz)
20. [x] Biquad topology switch to TPT/SVF for filters that are modulated fast (no zipper, stable at high Q)
21. [x] Fractional delay with cubic (Hermite) interpolation
22. [x] Allpass interpolated delay for modulation effects
23. [x] White, pink (Voss-McCartney / Paul Kellet) and brown noise sources
24. [x] Band-limited oscillators (PolyBLEP saw/square, sine table)
25. [x] Envelope generators (ADSR) for generators and gates
26. [x] DC blocker as a shared piece
27. [x] Hilbert transformer (allpass pair) for frequency shifter and envelope
28. [x] Phase vocoder core with phase locking (identity/scaled)
29. [x] WSOLA core for time stretching speech
30. [x] Resampler (windowed sinc, quality levels) for speed change and sample rate conversion

## B. Multiband Compressor rewrite (40)

31. [x] Move into the rack as a node with its own state per instance
32. [x] Crossovers: Linkwitz-Riley 4th order with all-pass phase compensation so bands sum flat
33. [x] Verify flat sum: all bands at unity measure within ±0.1 dB from 20 Hz to 20 kHz
34. [x] Crossover frequencies kept in order (low < mid < high) and away from Nyquist
35. [x] Crossover frequency changes glide (no clicks while dragging)
36. [x] Per-band soft knee
37. [x] Per-band detector: RMS (default) or peak
38. [x] Per-band gain reduction in the dB domain with attack/release ballistics
39. [x] Per-band makeup gain smoothed
40. [x] Per-band ratio up to ∞:1 (limit) and below 1:1 (upward expansion)
41. [x] Per-band lookahead (shared)
42. [x] Stereo link per band
43. [x] Band solo / bypass that click-free crossfades
44. [x] Output gain smoothed
45. [x] Output limiter with lookahead so it truly catches peaks (no overs with Brickwall on)
46. [x] Brickwall limiter: true-peak safe ceiling
47. [x] Margin applied to the ceiling as Premiere does
48. [x] Link Band Controls: moving one band's threshold moves all by the same amount
49. [x] Gain reduction meters per band published for the editor
50. [x] Input and output level meters per band
51. [x] Spectrum (input or output, per Spectrum on Input) published for the editor
52. [x] Presets: Broadcast, Classical Master, Enhance Highs, Enhance Lows, Pop Master, Rap Master, Rock Master, Hip Hop Master, Voice/Dialogue, Podcast Voice, De-mud, Tame Sibilance
53. [x] Editor: draggable crossover lines over the spectrum
54. [x] Editor: per-band threshold handles drawn on the spectrum
55. [x] Editor: band selector, per-band knobs (Threshold, Gain, Ratio, Attack, Release), Solo/Bypass
56. [x] Editor: limiter section and output section
57. [x] Editor: live gain reduction bars
58. [x] Defaults that do something audible but safe (gentle 2:1 voice-friendly bands)
59. [x] Remove the old in-`AudioFx` multiband path; old projects load into the node unchanged
60. [x] Unit test: band sum flat at unity
61. [x] Unit test: a loud band is reduced by the ratio, the other bands untouched
62. [x] Unit test: limiter holds the ceiling with Brickwall on
63. [x] Unit test: no NaN/denormals with silence, DC, full-scale noise
64. [x] Perf: under 1 % of one core at 48 kHz stereo on this machine
65. [x] Mid/Side mode (compress Mid and Side separately)
66. [x] Sidechain input from another track for ducking per band
67. [x] Knee width parameter exposed
68. [x] Detection mode exposed (Peak/RMS)
69. [x] Lookahead parameter exposed
70. [x] Auto makeup per band option

## C. Noise reduction (DeNoise, Audacity-style Noise Reduction) (40)

71. [x] DeNoise rewritten as spectral noise reduction (STFT) instead of a three-band gate
72. [x] Adaptive noise floor per bin (minimum statistics with bias correction)
73. [x] Decision-directed a priori SNR (Ephraim-Malah) gain for natural results
74. [x] Gain floor from Amount (0-100 % → 0 to 30 dB of reduction)
75. [x] Spectral smoothing of the gain mask over frequency (bands) to avoid musical noise
76. [x] Temporal smoothing: attack/release of the gain per bin
77. [x] Processing Focus weighting (all, low, mid, low+high, high) on the bin mask
78. [x] Output Noise Only gives exactly the removed part
79. [x] Gain parameter as output makeup
80. [x] Stereo-linked mask (one mask for both channels)
81. [x] Latency reported and compensated
82. [x] New "Noise Reduction" effect with a captured noise profile (Audacity's Get Noise Profile)
83. [x] Capture Noise Print from a selected range of a clip (timeline In/Out)
84. [x] Noise profile stored in the effect (serialized spectrum), survives save/load
85. [x] Noise Reduction (dB) parameter
86. [x] Sensitivity parameter (how far above the profile counts as signal)
87. [x] Frequency smoothing (bands) parameter
88. [x] Attack/decay time parameter
89. [x] Reduce / Residue output modes
90. [x] Isolate mode (keep the noise)
91. [x] Learn profile automatically from the quietest second when none is captured
92. [x] Adaptive Noise Reduction: switch to the same shared spectral core
93. [x] DeReverb rewritten spectrally (late-reverb power estimate per bin, subtract)
94. [x] DeHummer: tracking notches that follow drift of mains frequency (±1 Hz)
95. [x] DeHummer: Q per harmonic, and a "Filter" choice (Notch/Comb)
96. [x] DeHummer: Output Hum Only
97. [x] Hiss reduction (high-band spectral gate) as part of DeNoise focus "Higher" (standalone DeHiss done)
98. [x] Wind noise reduction (low-band adaptive high-pass)
99. [x] Plosive/pop reduction (low-frequency burst detector + HPF)
100. [x] Breath reduction (detect broadband low-level breaths between words)
101. [x] Mouth click removal (de-click tuned for speech)
102. [x] Crackle removal (vinyl)
103. [x] Click Removal (Audacity): threshold and max spike width, interpolated repair
104. [x] Automatic Click Remover rewritten with an AR model detector and LPC interpolation
105. [x] Clip Fix (Audacity): reconstruct clipped peaks with cubic/LPC
106. [x] Repair (Audacity): LPC interpolation across a short selected range
107. [x] Unit test: white noise under a tone, the tone keeps its level and the noise drops by the set amount
108. [x] Unit test: Output Noise Only + output = input
109. [x] Unit test: click is removed, the rest is bit-identical-ish
110. [x] Perf: spectral DeNoise under 3 % of one core at 48 kHz stereo

## D. Dynamics (50)

111. [x] Dynamics Processing (compressor) rebuilt on the shared gain computer
112. [x] Compressor: knee, detector mode, lookahead, link, sidechain HPF
113. [x] Compressor: auto makeup
114. [x] Compressor: gain reduction meter
115. [x] Single-band Compressor rebuilt on the shared core (RMS, knee)
116. [x] Tube-modeled Compressor: oversampled saturation
117. [x] Hard Limiter: lookahead brickwall, true-peak, no overs
118. [x] Hard Limiter: Link channels, release, input boost glide
119. [x] Dynamics: gate with hysteresis and range (not just open/close)
120. [x] Dynamics: expander with knee
121. [x] Dynamics: limiter with lookahead
122. [x] Dynamics: auto makeup like Premiere
123. [x] Noise Gate (Audacity): threshold, level reduction, attack, hold, decay, gate frequencies above
124. [x] Noise Gate: analyze noise level helper
125. [x] Compressor (Audacity 3.6 style): threshold, makeup, knee, ratio, lookahead, attack, release, and a curve preview
126. [x] Limiter (Audacity 3.6 style): soft/hard, input gain, limit to, hold, apply makeup
127. [x] Upward compressor
128. [x] Transient shaper (attack/sustain)
129. [x] De-Esser rebuilt: band-split, split-band vs wideband mode, listen to sidechain
130. [x] De-Esser: male/female presets
131. [x] Auto Duck (Audacity): duck music under a control track (voice)
132. [x] Auto Duck: duck amount, inner/outer fade, threshold, max pause
133. [x] Sidechain compressor from another track
134. [x] Leveler / AGC (Audacity Leveller): slow gain riding to a target
135. [x] Vocal rider (target loudness, range)
136. [x] Loudness maximizer (lookahead limiter + soft clip)
137. [x] Clipper (hard/soft, oversampled)
138. [x] Envelope follower to automation (for creative ducking)
139. [x] Parallel (NY) compression mix knob on all compressors
140. [x] Compressor detector stereo link options (max, average, independent)
141. [x] Gain reduction history graph in editors
142. [x] Transfer curve drawing in editors (live dot)
143. [x] Unit test: compressor static curve matches threshold/ratio/knee within 0.5 dB
144. [x] Unit test: limiter never exceeds ceiling (sample peak) on a square wave burst
145. [x] Unit test: gate attenuates below threshold by range
146. [x] Unit test: auto duck reduces music by the amount while voice plays
147. [x] Unit test: attack/release time constants measured within 20 %
148. [x] Presets for Dynamics Processing (Voice Leveler, Broadcast Limiter, Gentle Glue, Heavy Squash)
149. [x] Presets for Hard Limiter (-0.1, -1 dBTP, -3)
150. [x] Presets for Noise Gate (Voice, Drum)
151. [x] Dynamics: soft clip oversampled
152. [x] Expander: downward expander effect with ratio and range
153. [x] Ducking in Essential Sound (Music tagged clips duck under Dialogue)
154. [x] Essential Sound Dialogue: Reduce Noise uses new DeNoise
155. [x] Essential Sound Dialogue: Reduce Rumble (HPF), DeHum, DeEss, Reduce Reverb use rebuilt effects
156. [x] Essential Sound Dialogue: Enhance Speech (speech-band EQ + noise reduction) slider
157. [x] Essential Sound Dialogue: Auto Match loudness to -23/-24/-16 LUFS
158. [x] Essential Sound Music: Stretch duration (remix) unchanged, ducking added
159. [x] Essential Sound Ambience: Stereo width via Stereo Expander
160. [x] Essential Sound Loudness: Auto-Match to target for each type

## E. EQ and filters (45)

161. [x] Simple Parametric EQ: smoothed (no zipper on automation)
162. [x] Highpass/Lowpass: slope choice (6/12/18/24/36/48 dB/oct) and resonance
163. [x] Bandpass and Notch: smoothed, stable at high Q
164. [x] Parametric Equalizer: band types per band (bell, shelf, notch, HP, LP, tilt)
165. [x] Parametric Equalizer: dynamic EQ per band (threshold/ratio)
166. [x] Parametric Equalizer: Mid/Side per band
167. [x] Parametric Equalizer: analyzer (pre/post) in the editor
168. [x] Parametric Equalizer: drag nodes on the curve, wheel for Q
169. [x] Parametric Equalizer: proportional Q
170. [x] Parametric Equalizer: output auto-gain
171. [x] Linear-phase mode (FFT convolution) for the Parametric Equalizer
172. [x] Graphic EQ: constant-Q, band interaction compensated so sliders mean what they say
173. [x] Graphic EQ (Audacity): draw curve mode with any number of points
174. [x] Filter Curve EQ (Audacity): free curve, linear/log frequency, FIR length
175. [x] Filter Curve EQ: presets (Bass Boost, Treble Cut, Telephone, AM Radio, RIAA, Walkie-talkie)
176. [x] Bass and Treble (Audacity): shelves at 250 Hz / 4 kHz with volume and link
177. [x] Bass/Treble effects rebuilt to Audacity's curves
178. [x] Scientific Filter: correct Chebyshev and Elliptic design checked against reference
179. [x] FFT Filter: point curve interpolated in log frequency, phase-free
180. [x] Tilt EQ
181. [x] Telephone / radio filter effect
182. [x] Match EQ (match the spectrum of a reference clip)
183. [x] Auto EQ for speech (pull down boxiness/mud)
184. [x] Resonant filter with envelope (auto-filter)
185. [x] Comb filter effect
186. [x] Formant filter (vowel shaper)
187. [x] All-pass phase rotator (for voice peaks)
188. [x] Loudness compensation (Fletcher-Munson) EQ
189. [x] Response curve shown live in Effect Controls for every EQ/filter
190. [x] Unit test: every EQ curve matches its design within 0.5 dB
191. [x] Unit test: Highpass slopes measure 6/12/.../48 dB per octave
192. [x] Unit test: Graphic EQ band at +12 measures +12 ± 1 dB at its center
193. [x] Unit test: Filter Curve EQ follows its points within 1 dB
194. [x] Unit test: filters stable (no blow-up) when automated 20 Hz↔20 kHz per block
195. [x] Presets: Parametric EQ (Vocal Presence, Low Cut, Loudness, De-Mud, Air, Phone)
196. [x] Presets: Graphic EQ (Rock, Pop, Jazz, Classical, Speech)
197. [x] EQ editor shows band frequencies and gains as hot numbers
198. [x] EQ editor: solo a band (listen)
199. [x] EQ editor: A/B compare
200. [x] EQ editor: undo per drag
201. [x] Spectrum analyzer as an effect (Frequency Analysis window, Audacity's Plot Spectrum)
202. [x] Plot Spectrum: size, window, axis (linear/log), export to text
203. [x] Notch Filter: Premiere's six notches with widths, smoothed
204. [x] Simple Notch: output notch only
205. [x] Vocal Reduction and Isolation (Audacity): remove/isolate center, low/high cut

## F. Time and pitch (35)

206. [x] Pitch Shifter rebuilt: phase-vocoder (formant optional) instead of a two-tap delay
207. [x] Pitch Shifter: Precision (low/medium/high latency), Formant preservation
208. [x] Pitch Shifter: Semitones ±24, cents, ratio display
209. [x] Change Pitch (Audacity): from/to note, semitones, frequency, percent
210. [x] Change Tempo (Audacity): percent, BPM, length; high quality stretching
211. [x] Change Speed (Audacity): RPM presets (33⅓, 45, 78), percent
212. [x] Change Speed and Pitch together (vari-speed) as a clip operation
213. [x] Paulstretch (Audacity): stretch factor, time resolution
214. [x] Sliding Stretch (Audacity): tempo and pitch that change over the clip
215. [x] Time stretch with transient preservation (Speed/Duration > Algorithm > Percussive)
216. [x] Maintain Audio Pitch for speed changes upgraded to WSOLA/phase vocoder
217. [x] Reverse clip audio (Audacity Reverse)
218. [x] Vocoder (Audacity): carrier track/tone, bands, output
219. [x] Auto-Tune style pitch correction (scale, speed)
220. [x] Harmonizer (pitch + dry)
221. [x] Octaver (sub octave)
222. [x] Frequency shifter (Hilbert)
223. [x] Ring modulator
224. [x] Doppler effect
225. [x] Tape stop / start effect
226. [x] Pitch detection readout (Audacity's Plot Spectrum peak)
227. [x] Unit test: pitch +12 doubles the frequency of a sine (within 1 %)
228. [x] Unit test: Change Tempo keeps pitch and changes length by the factor
229. [x] Unit test: Paulstretch output length = factor × input
230. [x] Unit test: Reverse is exact
231. [x] Pitch Shifter latency compensated
232. [x] Pitch Shifter: crossfade window adapts to the pitch period (less warble on voice) (superseded: the Pitch Shifter is now a phase-locked vocoder, with no grain crossfade to warble)
233. [x] Speed/Duration dialog: audio quality choice (Fast/High)
234. [x] Time Remapping keeps pitch when asked (linked audio with Maintain Audio Pitch follows its picture's remap)
235. [x] Pitch Shifter presets (Chipmunk, Deep Voice, Octave Up/Down, Robot)
236. [x] Formant shift effect (voice gender)
237. [x] Varispeed/tape effect with wow/flutter
238. [x] Time-stretch clip offline into a new file (render)
239. [x] Pitch Shifter: stereo phase coherent (left/right share phases)
240. [x] Perf: pitch shifter under 3 % of one core

## G. Modulation (30)

241. [x] Chorus/Flanger rebuilt: multiple voices, cubic interpolation, smoothed controls
242. [x] Chorus (Premiere): voices, delay, rate, depth, feedback, spread, mix
243. [x] Flanger: through-zero option
244. [x] Phaser rebuilt on SVF/allpass with smooth sweep, stereo phase, feedback
245. [x] Phaser (Audacity): stages, dry/wet, LFO frequency, start phase, depth, feedback, output gain
246. [x] Wahwah (Audacity): LFO frequency, phase, depth, resonance, frequency offset
247. [x] Auto-wah (envelope-driven)
248. [x] Tremolo (Audacity): waveform (sine, triangle, sawtooth, inverse saw, square), start phase, wet level, frequency
249. [x] Vibrato
250. [x] Auto-pan
251. [x] Rotary speaker (Leslie)
252. [x] Ensemble / string chorus
253. [x] LFO sync to sequence tempo (BPM)
254. [x] Unit test: tremolo depth and rate measured
255. [x] Unit test: phaser notches move between min and max
256. [x] Unit test: chorus with mix 0 is transparent
257. [x] Presets: Chorus (Subtle, Wide, 80s), Flanger (Jet, Metallic), Phaser (Slow, Fast, Deep)
258. [x] Modulation effects keep phase across chunk boundaries (no clicks)
259. [x] LFO shape choice on Chorus/Flanger/Phaser
260. [x] Stereo phase offset on all LFOs
261. [x] Flanger (Premiere): special effects and inverted modes verified
262. [x] Phaser editor: animated notch display
263. [x] Modulation effects: smoothed rate changes
264. [x] Bit crusher / sample-rate reducer
265. [x] Tremolo with tempo sync
266. [x] Stereo chorus with mono compatibility check
267. [x] Vintage tape chorus (wow/flutter)
268. [x] Pitch-modulated vibrato with depth in cents
269. [x] Unit test: modulation effects finite under extreme params
270. [x] Perf: chorus/phaser < 1 % of one core

## H. Delay and reverb (35)

271. [x] Delay rebuilt: smoothed time (tape-like glide), filtered feedback, ping-pong, stereo
272. [x] Delay: tempo sync (note values)
273. [x] Echo (Audacity): delay time, decay factor
274. [x] Analog Delay: saturation in loop, Trash and Spread verified
275. [x] Multitap Delay: per-tap pan and filters
276. [x] Studio Reverb rebuilt (Premiere): room size, decay, early reflections, diffusion, high/low damping, pre-delay, width, dry/wet levels
277. [x] Studio Reverb: FDN (8-line feedback delay network) with modulation (no metallic ring)
278. [x] Reverb (Audacity): room size, pre-delay, reverberance, damping, tone low/high, wet gain, dry gain, stereo width, wet only
279. [x] Reverb presets: Vocal I/II, Bathroom, Small Room Bright/Dark, Medium Room, Large Room, Church Hall, Cathedral, Big Cave (Audacity's list)
280. [x] Convolution Reverb: partitioned FFT convolution (long IRs in real time)
281. [x] Convolution Reverb: built-in impulses synthesized at better quality
282. [x] Convolution Reverb: IR file loader with resampling
283. [x] Surround Reverb verified at 5.1
284. [x] Plate reverb algorithm (Dattorro)
285. [x] Spring reverb
286. [x] Gated reverb
287. [x] Reverse reverb (offline)
288. [x] Shimmer reverb (pitch in the loop)
289. [x] Reverb tail continues after the clip ends (effect tail length)
290. [x] Delay tail continues after the clip ends
291. [x] Unit test: reverb RT60 within 25 % of the set decay
292. [x] Unit test: delay echoes land at the set time ± 1 sample
293. [x] Unit test: feedback < 100 % always decays
294. [x] Reverb: freeze mode
295. [x] Reverb: early reflections only mode
296. [x] Ducking delay (echo ducks under the dry signal)
297. [x] Slapback preset
298. [x] Delay: highpass/lowpass in the feedback path
299. [x] Reverb: low cut / high cut on the wet signal
300. [x] Reverb editor: decay curve drawing
301. [x] Delay editor: tap display
302. [x] Perf: Studio Reverb < 2 % of one core
303. [x] Reverb mono compatibility (width 0 = mono)
304. [x] Room simulation presets for dialogue (car, phone booth, hallway, outdoor)
305. [x] Convolution: wet-only output for sends

## I. Distortion and saturation (20)

306. [x] Distortion rebuilt: oversampled waveshaping
307. [x] Distortion (Audacity): types Hard Clipping, Soft Clipping, Soft Overdrive, Medium Overdrive, Hard Overdrive, Cubic Curve, Even Harmonics, Expand and Compress, Leveller, Rectifier, Hard Limiter 1413
308. [x] Distortion: DC block, threshold, noise floor, parameter 1/2, repeats
309. [x] Distortion (Premiere): positive/negative curves
310. [x] Tape saturation
311. [x] Tube saturation (asymmetric, even harmonics)
312. [x] Exciter / harmonic enhancer (Mastering's exciter rebuilt)
313. [x] Bit crusher
314. [x] Guitar Suite: amps as proper cabinet IR + tone stack
315. [x] Guitar Suite: distortion oversampled
316. [x] Unit test: aliasing below -60 dB for a 5 kHz sine at drive 100 % (oversampled)
317. [x] Unit test: distortion with drive 0 is transparent
318. [x] Presets: Distortion (Warm Overdrive, Fuzz Box, Radio Crunch, Megaphone)
319. [x] Megaphone / bullhorn effect
320. [x] Walkie-talkie effect
321. [x] Lo-fi effect (bit depth, sample rate, noise)
322. [x] Saturation drive auto-gain (louder ≠ better)
323. [x] Waveshaper curve editor
324. [x] Perf: oversampled distortion < 2 % of one core
325. [x] Distortion mix and output gain smoothed

## J. Restoration and repair (35)

326. [x] Automatic Click Remover: Premiere params (threshold, complexity) + detection overlay (Clip > Find Clicks marks what it would repair)
327. [x] Automatic Phase Correction (Premiere): time alignment between L/R
328. [x] Phase invert per channel
329. [x] DC offset removal (Audacity Normalize option)
330. [x] Mono-maker below a frequency
331. [x] Hum removal: auto-detect 50/60 Hz
332. [x] Spectral repair: paint a time-frequency area and fill from neighbours (Spectral Repair tool: drag a box on the clip spectrogram)
333. [x] Spectral delete (Audacity spectral editing): remove a frequency band over a time range
334. [x] Spectral editing tools: frequency select, center/width, notch/boost/cut
335. [x] Spectrogram view for audio clips (Audacity's track view)
336. [x] Spectrogram settings: window, size, scale (linear, log, mel, bark, ERB), gain/range, colors
337. [x] Multi-view (waveform + spectrogram) for a clip
338. [x] Clip Fix threshold UI with clipped-sample count
339. [x] Find Clipping (Audacity): mark clipped regions as markers
340. [x] Silence Finder / Label Sounds (Audacity): markers at silences or sounds
341. [x] Truncate Silence (Audacity): detect, truncate or compress silences in a clip
342. [x] Remove silences in the timeline (ripple delete detected gaps)
343. [x] Sound Finder (marks regions of sound)
344. [x] Beat Finder (marks beats)
345. [x] Noise print shown as a curve in the editor
346. [x] Restoration presets (Podcast Cleanup, Interview Rescue, Vinyl Restore, Phone Call)
347. [x] Speech enhancement chain one-click (HPF + DeNoise + DeEss + Compressor + Limiter)
348. [x] Room tone generator from a noise print (fill gaps)
349. [x] Loudness equalization across clips (Match Loudness)
350. [x] Repair: interpolate a dropout (zeros) automatically
351. [x] Unit test: Clip Fix restores a clipped sine within 2 dB of the original peak
352. [x] Unit test: Truncate Silence shortens a clip with gaps by the expected amount
353. [x] Unit test: Find Clipping finds the clipped runs
354. [x] Unit test: Label Sounds finds three tone bursts
355. [x] Unit test: DC removal leaves mean 0
356. [x] DeHummer: auto frequency
357. [x] Spectral repair perf (offline, progress bar)
358. [x] Hum/buzz profile from a selection
359. [x] Restoration effects keep latency compensated
360. [x] Wow and flutter removal (pitch tracking) – experimental

## K. Stereo and spatial (20)

361. [x] Stereo Expander rebuilt: width with mono-safe low frequencies (bass mono below X Hz)
362. [x] Stereo Expander: correlation meter in the editor
363. [x] Mid/Side encoder/decoder effect
364. [x] Haas widener
365. [x] Stereo to mono (sum) with phase-safe options
366. [x] Channel balance / pan law choice (0, -3, -4.5, -6 dB)
367. [x] Stereo rotation
368. [x] Binaural panner for stereo (HRTF-lite) (Panner - Ambisonics on a stereo track: spherical-head ITD, shadow and pinna, tested)
369. [x] Vectorscope / goniometer in Lumetri-like audio scopes panel
370. [x] Phase correlation meter on the Audio Track Mixer master
371. [x] Upmix stereo → 5.1
372. [x] Downmix 5.1 → stereo with ITU coefficients
373. [x] Unit test: width 0 gives L == R
374. [x] Unit test: width 100 is transparent
375. [x] Unit test: bass mono below crossover
376. [x] Auto-pan with tempo sync
377. [x] Stereo delay (independent L/R times)
378. [x] Center channel extractor
379. [x] Panner - Ambisonics verified
380. [x] Binauralizer verified

## L. Loudness, metering and analysis (35)

381. [x] Loudness Normalization (Audacity): normalize a clip to LUFS or RMS target (offline)
382. [x] Normalize (Audacity): peak, remove DC, independent channels
383. [x] Amplify (Audacity): new peak amplitude, allow clipping
384. [x] Audio Gain dialog: Normalize to LUFS option
385. [x] Match Loudness across selected clips (Essential Sound Auto-Match)
386. [x] Loudness Meter: short-term/momentary history graph
387. [x] Loudness Radar: drawn radar
388. [x] Export: loudness normalization option (target, true peak) for the whole mix
389. [x] Export: loudness report (integrated, LRA, TP) after export
390. [x] Contrast analysis (Audacity): foreground vs background RMS for WCAG
391. [x] Plot Spectrum window
392. [x] Measure RMS (Audacity) for a selection
393. [x] Clip statistics (peak, RMS, DC, LUFS, clipped samples) in Properties/Info
394. [x] Audio Track Mixer meters: peak + RMS, LUFS option
395. [x] Master meter: true peak and LUFS short-term readout
396. [x] Meter ballistics options (PPM, VU, K-14/K-20, digital)
397. [x] Meter clip indicators that hold until clicked
398. [x] Spectrum analyzer panel (realtime)
399. [x] Spectrogram analyzer panel (realtime)
400. [x] Phase scope panel
401. [x] Unit test: Loudness Normalization hits target ±0.5 LU
402. [x] Unit test: Normalize peak hits target ±0.1 dB
403. [x] Unit test: Contrast measures 20 dB for a 20 dB difference
404. [x] Unit test: clip statistics on a known sine
405. [x] Loudness standards presets (EBU R128 -23, ATSC A/85 -24, Spotify -14, YouTube -14, Apple -16, Podcast -16, Netflix -27 dialog)
406. [x] Dialogue-gated loudness (speech detection)
407. [x] Peak meter decay rate setting
408. [x] Meter range setting (-60/-90/-120 dB)
409. [x] Audio waveforms: rectified vs full, log (dB) waveform scale
410. [x] Waveform clipping shown in red
411. [x] Loudness readout per clip in the timeline tooltip
412. [x] Analyze sequence loudness offline (fast, multi-thread)
413. [x] Analysis reports exportable as CSV
414. [x] Spectral centroid / brightness analysis
415. [x] BPM detection for music clips

## M. Generators (20)

416. [x] Tone generator (Audacity): sine/square/saw/square-no-alias, frequency, amplitude, duration
417. [x] Chirp generator: start/end frequency and amplitude, linear/log interpolation
418. [x] Noise generator: white/pink/brownian, amplitude, duration
419. [x] DTMF tones generator: sequence, duty cycle, amplitude
420. [x] Silence generator (insert silence into a clip/timeline)
421. [x] Rhythm Track generator: tempo, beats per bar, number of bars, beat sound
422. [x] Pluck generator
423. [x] Risset drum generator
424. [x] Bars and Tone audio verified at -20 dBFS 1 kHz (default -12 dB as Premiere's; the New Item dialog's tone level gives -20)
425. [x] Generated media appear in the Project panel as audio clips (no files needed until export)
426. [x] Generators render to WAV beside the project
427. [x] Unit test: Tone frequency and amplitude exact
428. [x] Unit test: Chirp sweeps between the set frequencies
429. [x] Unit test: DTMF tones decode
430. [x] Unit test: Pink noise spectrum slopes -3 dB/oct ± 1
431. [x] Room tone / ambience generator
432. [x] Beep/censor tone over a range (bleep a word)
433. [x] Countdown beeps (2-pop)
434. [x] Metronome click track
435. [x] Generator dialog in the Project panel New Item menu

## N. Clip and timeline sound editing (Audacity Edit/Select/Effect operations) (45)

436. [x] Process clip audio offline with any effect (Audacity "Apply effect" = render and replace with effects)
437. [x] Fade In / Fade Out (Audacity) on clip audio with curves (linear, log, exp, S-curve)
438. [x] Adjustable Fade (Audacity): fade type, mid-fade, start/end gain, units
439. [x] Crossfade Clips (Audacity) between adjacent clips
440. [x] Crossfade Tracks
441. [x] Studio Fade Out
442. [x] Audio transitions: Constant Gain, Constant Power, Exponential Fade verified curves
443. [x] Audio transitions: Logarithmic, S-curve, Equal power variations
444. [x] Clip gain envelope (Audacity Envelope tool) = volume keyframes, smoothed playback
445. [x] Volume keyframes interpolate in dB (natural fades), not linear amplitude
446. [x] Pan keyframes smoothed (no zipper)
447. [x] Effect parameter automation interpolated per sample block, not per chunk
448. [x] Draw tool: edit individual samples when zoomed in (Audacity)
449. [x] Zoom to sample level in the timeline waveform (zooming past the closest frame zoom opens the Sample View under the lanes; the lanes themselves stop at 80 px a frame, since scene-graph positions are floats and jitter past ~16 M px)
450. [x] Snap to zero crossings (Audacity "At Zero Crossings") – the Sample View's selection; timeline cuts stay on frames
451. [x] Split cut / split delete (Audacity) on audio
452. [x] Silence audio (Audacity Edit > Silence) on a range
453. [x] Duplicate a range to a new track
454. [x] Trim audio to range
455. [x] Sync-lock tracks (exists) verified for audio edits
456. [x] Labels track (Audacity) mapped to markers with ranges
457. [x] Mix and Render tracks to a new track (Audacity Mix and Render)
458. [x] Resample clip to the project rate (offline, high quality)
459. [x] Stereo track to mono (Audacity Tracks > Mix > Mix Stereo Down to Mono)
460. [x] Split stereo to mono (exists as Breakout) verified
461. [x] Align tracks (start to zero, to cursor, end to end)
462. [x] Recording: punch-in on a range with pre-roll
463. [x] Recording: input level meter and gain
464. [x] Recording: monitor input
465. [x] Recording: overdub with latency correction
466. [x] Effect presets: save/load user presets for every audio effect
467. [x] Effect presets: factory presets menu in the effect header
468. [x] Effect A/B compare and reset per audio effect
469. [ ] Effect "preview" (play the selection with the effect while the dialog is open)
470. [x] Macros (Audacity): apply a chain of effects to many clips at once
471. [x] Batch process audio files (Macro on files) from the Project panel
472. [x] Repeat last audio effect (Ctrl+R)
473. [x] Effect chain copy/paste between clips and tracks
474. [x] Clip effect bypass all (audio) toggle
475. [x] Chain latency shown per track
476. [x] Clip-level audio effects tail (reverb rings past the clip edge)
477. [x] Track freeze (render track effects to a temporary file, unfreeze)
478. [x] Audio scrubbing at sample level with Shift (Audacity Scrub/Seek) – Shift+drag in the Sample View
479. [x] Play-at-speed (Audacity transcription toolbar)
480. [x] Loop playback of a range with click-free loop points

## O. Effect editors and mixer UI (12)

481. [x] Audio effect editors open from the Audio Track Mixer insert (double-click), not just Effect Controls
482. [x] Insert slot shows effect bypass state and opens a menu with Edit/Bypass/Remove/Presets
483. [x] Mixer insert dropdown lists every audio effect by category (incl. new ones)
484. [x] Dynamics editors show transfer curve + gain reduction meter
485. [x] Spectral effects editors show the spectrum and the gain mask
486. [x] Knobs in editors support fine drag (Shift) and double-click reset
487. [x] Editors resizable and remember their size
488. [ ] Effect names match Premiere's list exactly and Audacity's extras live under "Audio Effects/Audacity"
489. [x] Search finds audio effects by Audacity names too
490. [x] Track fx editor works for clip effects as well
491. [x] Meters inside editors update at 30 fps without UI-thread stalls
492. [x] Editor parameter changes are undoable as one step per drag

## P. Quality, tests and performance (8)

493. [x] Offline effect test harness: run any effect on test signals, measure response/THD/levels
494. [x] Every audio effect passes "finite under extreme parameters" test
495. [x] Every audio effect passes "silence in → silence out (or tail) " test
496. [x] Every audio effect bit-stable across chunk sizes (64 vs 4096 frames)
497. [x] Whole audio chain perf budget measured on 2 threads
498. [x] Effects allocate nothing in the audio thread after setup
499. [x] Documentation page listing every audio effect, what it does, and its parameters
500. [x] Changelog entry for the audio overhaul
