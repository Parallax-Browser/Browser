# TODO

Order: first web standards, then performance, then YouTube. No WebRTC, WebGL or WebAssembly for now.

## Web view
- [ ] Try the Wii examples (static and module) on real hardware
- [ ] `<select>` lists in the web view
- [ ] Web view: video on the Wii, check redirect targets against the block list
- [ ] User scripts in frames
- [ ] Module: check the version of program and module before loading

## Web standards
- [ ] Custom Elements (about 14 % of the web platform tests)
- [ ] Shadow DOM (about 15 %)
- [ ] NodeList and HTMLCollection as separate types, Range and Selection
- [ ] domparsing: innerHTML/outerHTML serialisation, DOMParser cases (about 7 %)
- [ ] CSS animations and transitions that really run (today only their events fire)
- [ ] CSS multi-column, `background-origin`, gradient inside text for `background-clip: text`
- [ ] CSS `rotate`, `scale`, `transform-origin`; selectors `:dir()`, `::part()`, `:nth-child(of)`
- [ ] Forms and HTML element behaviour (html/semantics, about 32 %)
- [ ] XHR and fetch: the tests that need a full WPT server
- [ ] EventSource, XPath, `document.fonts`, `matchMedia` change events

## JavaScript
- [ ] RegExp `Symbol.match/replace/search/split`, `v` flag set operations, modifiers, duplicate group names
- [ ] Resizable ArrayBuffer, DataView BigInt and Float16
- [ ] `JSON.rawJSON`, `Intl.Segmenter`, `Intl.DisplayNames`, `Iterator.concat`, `using`, `accessor`
- [ ] Run the whole of test262 again

## Performance
- [ ] Measure on real pages (load time, scripts, layout, memory)
- [ ] Inline caches for property access
- [ ] Incremental style and layout for large pages
- [ ] Wii: speed and memory on real hardware

## Real pages
- [ ] YouTube: data does not reach the watch page element, start page empty
- [ ] GitHub: TypeError in page scripts
- [ ] Wii video player: check sound and picture on hardware

## Quality
- [ ] Run dom-fuzz, es3-fuzz and html-fuzz longer
- [ ] CJK glyphs (boxes today), GB18030 four-byte sequences, JIS X 0212
- [ ] CSS 2.1 test suite
