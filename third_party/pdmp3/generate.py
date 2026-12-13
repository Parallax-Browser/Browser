import re, sys
s = open(sys.argv[1], encoding='utf-8', errors='replace').read()
def sub(old, new, c=1):
    global s
    assert s.count(old) == c, (s.count(old), old[:80]); s = s.replace(old, new)
def cut(a, b, repl=''):
    global s
    i = s.index(a); j = s.index(b, i); s = s[:i] + repl + s[j:]
sub('#include <unistd.h>\n', '')
for inc in ('#include <fcntl.h>\n', '#include <sys/ioctl.h>\n', '#ifdef OUTPUT_SOUND\n#include <sys/soundcard.h>\n#endif\n'): sub(inc, '')
s, n = re.subn(r'static void Error\(const char \*s,int e\)\{.*?\n\}\n', '', s, flags=re.S); assert n == 1
sub('static void Error(const char *s,int e);\n', '')
i = s.index('#ifdef OUTPUT_RAW\n/****'); j = s.index('#endif /* #ifndef PDMP3_HEADER_ONLY') if '#endif /* #ifndef PDMP3_HEADER_ONLY' in s else s.rindex('#endif')
s = s[:i] + '''
/* One complete MPEG-1 layer III frame (header included, length checked by the caller) to interleaved stereo.
 * Returns 1152, or 0 if the frame cannot be decoded (bit reservoir not filled yet, broken data). */
int pdmp3_frame(pdmp3_handle *id, const unsigned char *frame, unsigned len, short *pcm) {
  if (len > INBUF_SIZE - 8) return 0;
  memcpy(id->in, frame, len); memset(id->in + len, 0, 8);
  id->istart = 0; id->iend = len; id->processed = 0;
  if (Read_Frame(id) != PDMP3_OK) return 0;
  Decode_L3(id);
  for (int gr = 0; gr < 2; gr++) for (int i = 0; i < 576; i++) {
    unsigned v = id->out[gr][i]; pcm[(gr * 576 + i) * 2] = (short)(v >> 16); pcm[(gr * 576 + i) * 2 + 1] = (short)(v & 0xffff);
  }
  return 1152;
}
void *pdmp3_new_stream(void) {
  pdmp3_handle *id = calloc(1, sizeof *id);
  if (id) id->hsynth_init = id->synth_init = 1;
  return id;
}
int pdmp3_frame_opaque(void *h, const unsigned char *frame, unsigned len, short *pcm) { return pdmp3_frame(h, frame, len, pcm); }
''' + s[j:]
sub('  unsigned out[2][576];\n', '  unsigned out[2][576];\n  float store[2][32][18], v_vec[2][1024];\n')
sub('  static float store[2][32][18];\n', '  float (*store)[32][18] = id->store;\n')
sub('  static float g_synth_n_win[64][32],v_vec[2 /* ch */][1024];\n', '  static float g_synth_n_win[64][32];\n  float (*v_vec)[1024] = id->v_vec;\n')
sub('  unsigned  scalefac_l[2][2][21];    /* 0-4 bits */\n  unsigned  scalefac_s[2][2][12][3]; /* 0-4 bits */', '  unsigned  scalefac_l[2][2][23];    /* 0-4 bits */\n  unsigned  scalefac_s[2][2][13][3]; /* 0-4 bits */')
sub('static float pretab[21] = { 0,0,0,0,0,0,0,0,0,0,0,1,1,1,1,2,2,3,3,3,2 };', 'static float pretab[23] = { 0,0,0,0,0,0,0,0,0,0,0,1,1,1,1,2,2,3,3,3,2 };')
sub('      g_sf_band_indices[sfreq].l[id->g_side_info.region0_count[gr][ch] +\n        id->g_side_info.region1_count[gr][ch] + 2];', '      g_sf_band_indices[sfreq].l[id->g_side_info.region0_count[gr][ch] +\n        id->g_side_info.region1_count[gr][ch] + 2 > 22 ? 22 : id->g_side_info.region0_count[gr][ch] + id->g_side_info.region1_count[gr][ch] + 2];')
sub('  /* Read big_values using tables according to region_x_start */\n', '  if(id->g_side_info.big_values[gr][ch] > 288) id->g_side_info.big_values[gr][ch] = 288;\n  /* Read big_values using tables according to region_x_start */\n')
sub('    is_pos -= 4;\n', '    is_pos = is_pos > 4 ? is_pos - 4 : 0;\n  if(is_pos > 576) is_pos = 576;\n')
sub('  if(main_data_size > 1500) ERR("main_data_size = %d\\n",main_data_size);\n', '''  if(main_data_size > 1500) return(PDMP3_ERR);
  if(id->g_main_data_top > 511) {   /* later frames reach back at most 511 bytes */
    memmove(id->g_main_data_vec, id->g_main_data_vec + id->g_main_data_top - 511, 511 * sizeof id->g_main_data_vec[0]);
    id->g_main_data_top = 511;
  }
''')
sub('  id->g_main_data_ptr = &(id->g_main_data_vec[bit_pos >> 3]);', '  if((bit_pos >> 3) > 2040) bit_pos = 2040 * 8;\n  id->g_main_data_ptr = &(id->g_main_data_vec[bit_pos >> 3]);')
sub('  unsigned tmp;\n\n  tmp = id->g_main_data_ptr[0] >>', '  unsigned tmp;\n\n  if(id->g_main_data_ptr >= id->g_main_data_vec + 2040) return(0);\n  tmp = id->g_main_data_ptr[0] >>')
sub('  if(number_of_bits == 0) return(0);\n', '  if(number_of_bits == 0) return(0);\n  if(id->g_main_data_ptr >= id->g_main_data_vec + 2040) return(0);\n')
sub('!= 7) {\n    sfreq = id->g_frame_header.sampling_frequency; /* Setup sampling freq index */', '< 7) {\n    sfreq = id->g_frame_header.sampling_frequency; /* Setup sampling freq index */')
sub('  unsigned sfb_start,sfb_stop,is_pos,is_ratio_l,is_ratio_r,i,sfreq,win,win_len;\n  float left,right;', '  unsigned sfb_start,sfb_stop,is_pos,i,sfreq,win,win_len;\n  float left,right,is_ratio_l,is_ratio_r;')
sub('[sfb][win]) != 7) {', '[sfb][win]) < 7) {')
sub('        left = is_ratio_l = id->g_main_data.is[gr][0][i];\n        right = is_ratio_r = id->g_main_data.is[gr][0][i];', '        left = is_ratio_l * id->g_main_data.is[gr][0][i];\n        right = is_ratio_r * id->g_main_data.is[gr][0][i];')
s = '''#define NDEBUG 1
#define IMDCT_TABLES 1
#define IMDCT_NTABLES 1
#define POW34_TABLE 1
''' + s
s = re.sub(r'("(?:\\.|[^"\\\n])*"|\'(?:\\.|[^\'\\\n])*\')|/\*.*?\*/|//[^\n]*', lambda m: m.group(1) or '', s, flags=re.S)
s = re.sub(r'[ \t]+$', '', s, flags=re.M)
s = re.sub(r'\n{3,}', '\n\n', s).lstrip('\n')
open(sys.argv[2], 'w').write(s)
