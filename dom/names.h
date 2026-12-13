#ifndef DOM_NAMES_H
#define DOM_NAMES_H
#include <stdint.h>
#define DOM_TAGS(X) \
 X(a,"a") X(abbr,"abbr") X(acronym,"acronym") X(address,"address") X(applet,"applet") X(area,"area") X(b,"b") X(base,"base") \
 X(basefont,"basefont") X(bdo,"bdo") X(bgsound,"bgsound") X(big,"big") X(blink,"blink") X(blockquote,"blockquote") X(body,"body") X(br,"br") \
 X(button,"button") X(caption,"caption") X(center,"center") X(cite,"cite") X(code,"code") X(col,"col") X(colgroup,"colgroup") \
 X(dd,"dd") X(del,"del") X(dfn,"dfn") X(dir,"dir") X(div,"div") X(dl,"dl") X(dt,"dt") X(em,"em") X(embed,"embed") X(fieldset,"fieldset") \
 X(font,"font") X(form,"form") X(frame,"frame") X(frameset,"frameset") X(h1,"h1") X(h2,"h2") X(h3,"h3") X(h4,"h4") X(h5,"h5") X(h6,"h6") \
 X(head,"head") X(hr,"hr") X(html,"html") X(i,"i") X(iframe,"iframe") X(img,"img") X(input,"input") X(ins,"ins") X(isindex,"isindex") \
 X(kbd,"kbd") X(label,"label") X(legend,"legend") X(li,"li") X(link,"link") X(listing,"listing") X(map,"map") X(marquee,"marquee") \
 X(menu,"menu") X(meta,"meta") X(nobr,"nobr") X(noembed,"noembed") X(noframes,"noframes") X(noscript,"noscript") X(object,"object") \
 X(ol,"ol") X(optgroup,"optgroup") X(option,"option") X(p,"p") X(param,"param") X(plaintext,"plaintext") X(pre,"pre") X(q,"q") X(s,"s") \
 X(samp,"samp") X(script,"script") X(select,"select") X(small,"small") X(span,"span") X(strike,"strike") X(strong,"strong") \
 X(style,"style") X(sub,"sub") X(sup,"sup") X(table,"table") X(tbody,"tbody") X(td,"td") X(textarea,"textarea") X(tfoot,"tfoot") \
 X(th,"th") X(thead,"thead") X(title,"title") X(tr,"tr") X(tt,"tt") X(u,"u") X(ul,"ul") X(var,"var") X(wbr,"wbr") X(xmp,"xmp") \
 X(article,"article") X(aside,"aside") X(audio,"audio") X(canvas,"canvas") X(details,"details") X(dialog,"dialog") X(figcaption,"figcaption") \
 X(figure,"figure") X(footer,"footer") X(header,"header") X(hgroup,"hgroup") X(image,"image") X(keygen,"keygen") X(main,"main") X(math,"math") \
 X(menuitem,"menuitem") X(nav,"nav") X(rb,"rb") X(rp,"rp") X(rt,"rt") X(rtc,"rtc") X(ruby,"ruby") X(search,"search") X(section,"section") \
 X(source,"source") X(summary_el,"summary") X(svg,"svg") X(template,"template") X(track,"track") X(video,"video") \
 X(mi,"mi") X(mo,"mo") X(mn,"mn") X(ms,"ms") X(mtext,"mtext") X(mglyph,"mglyph") X(malignmark,"malignmark") \
 X(annotation_xml,"annotation-xml") X(foreignObject,"foreignObject") X(desc,"desc") X(font_face,"font-face")
#define DOM_ATTRS(X) \
 X(abbr,"abbr") X(accept,"accept") X(accept_charset,"accept-charset") X(accesskey,"accesskey") X(action,"action") X(align,"align") \
 X(alink,"alink") X(alt,"alt") X(archive,"archive") X(axis,"axis") X(background,"background") X(bgcolor,"bgcolor") X(border,"border") \
 X(bordercolor,"bordercolor") X(cellpadding,"cellpadding") X(cellspacing,"cellspacing") X(char,"char") X(charoff,"charoff") X(charset,"charset") \
 X(checked,"checked") X(cite,"cite") X(class,"class") X(classid,"classid") X(clear,"clear") X(code,"code") X(codebase,"codebase") \
 X(codetype,"codetype") X(color,"color") X(cols,"cols") X(colspan,"colspan") X(compact,"compact") X(content,"content") X(coords,"coords") \
 X(data,"data") X(datetime,"datetime") X(declare,"declare") X(defer,"defer") X(dir,"dir") X(disabled,"disabled") X(enctype,"enctype") \
 X(face,"face") X(for,"for") X(frame,"frame") X(frameborder,"frameborder") X(headers,"headers") X(height,"height") X(href,"href") \
 X(hreflang,"hreflang") X(hspace,"hspace") X(http_equiv,"http-equiv") X(id,"id") X(ismap,"ismap") X(label,"label") X(lang,"lang") \
 X(language,"language") X(leftmargin,"leftmargin") X(link,"link") X(longdesc,"longdesc") X(marginheight,"marginheight") \
 X(marginwidth,"marginwidth") X(maxlength,"maxlength") X(media,"media") X(method,"method") X(multiple,"multiple") X(name,"name") \
 X(nohref,"nohref") X(noresize,"noresize") X(noshade,"noshade") X(nowrap,"nowrap") X(object,"object") X(profile,"profile") X(prompt,"prompt") \
 X(readonly,"readonly") X(rel,"rel") X(rev,"rev") X(rows,"rows") X(rowspan,"rowspan") X(rules,"rules") X(scheme,"scheme") X(scope,"scope") \
 X(scrolling,"scrolling") X(selected,"selected") X(shape,"shape") X(size,"size") X(span,"span") X(src,"src") X(standby,"standby") \
 X(start,"start") X(style,"style") X(summary,"summary") X(tabindex,"tabindex") X(target,"target") X(text,"text") X(title,"title") \
 X(topmargin,"topmargin") X(type,"type") X(usemap,"usemap") X(valign,"valign") X(value,"value") X(valuetype,"valuetype") X(version,"version") \
 X(vlink,"vlink") X(vspace,"vspace") X(width,"width") X(wrap,"wrap")
enum { T_NONE = 0,
#define X(id, s) T_##id,
 DOM_TAGS(X)
#undef X
 T__LAST };
enum { A_NONE = 0,
#define X(id, s) A_##id,
 DOM_ATTRS(X)
#undef X
 A__LAST };
extern uint32_t dom_a_atom[A__LAST];
#endif
