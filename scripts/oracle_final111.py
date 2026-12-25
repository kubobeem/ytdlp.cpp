"""Oracle group111: safari/francetv/weibo/abematv/archiveorg/cbs/douyutv (17).
Upstream Python on same fixtures as C++ test; no real site. Credential-shaped
fixtures are PLACEHOLDER; logs scrub Authorization/token/auth/device/aks.
Douyu JS signing is stubbed to PLACEHOLDER params (C++ takes them from params).
Abema secret-key AKS generation runs upstream but is never printed.
"""
import io, json, os, re, sys
sys.path.insert(0, os.path.expanduser('~/workspace/ytdlp-cpp'))
from yt_dlp.extractor.common import InfoExtractor
from yt_dlp.extractor.safari import SafariIE, SafariApiIE, SafariCourseIE
from yt_dlp.extractor.francetv import FranceTVIE, FranceTVSiteIE, FranceTVInfoIE
from yt_dlp.extractor.weibo import WeiboIE, WeiboVideoIE, WeiboUserIE
from yt_dlp.extractor.abematv import AbemaTVIE, AbemaTVTitleIE
from yt_dlp.extractor.archiveorg import ArchiveOrgIE, YoutubeWebArchiveIE
from yt_dlp.extractor.cbs import CBSIE, ParamountPressExpressIE
from yt_dlp.extractor.douyutv import DouyuTVIE, DouyuShowIE, DouyuBaseIE
def j(o): return json.dumps(o)
M3U8="#EXTM3U\n#EXT-X-STREAM-INF:BANDWIDTH=800000,RESOLUTION=640x360,CODECS=\"avc1.4d401e,mp4a.40.2\"\nlow.m3u8\n#EXT-X-STREAM-INF:BANDWIDTH=2500000,RESOLUTION=1280x720,CODECS=\"avc1.64001f,mp4a.40.2\"\nhigh.m3u8\n"
M3U8S="#EXTM3U\n#EXT-X-STREAM-INF:BANDWIDTH=800000,RESOLUTION=640x360,CODECS=\"avc1.4d401e,mp4a.40.2\"\nonly.m3u8\n"
PAGES={}
def base(u): return u.split('?')[0].split('#')[0]
# safari
PAGES['https://learning.oreilly.com/library/view/course-name/course123/part1.html']='<div data-reference-id="ref-123" data-partner-id="111" data-ui-id="222"></div>'
PAGES['https://learning.oreilly.com/api/v1/book/course123/chapter/part1.html']=j({'web_url':'https://learning.oreilly.com/library/view/course-name/course123/part1.html','natural_key':['course123','part1.html']})
PAGES['https://learning.oreilly.com/api/v1/book/course123/']=j({'title':'Course Title','chapters':['https://learning.oreilly.com/api/v1/book/course123/chapter/part1.html','https://learning.oreilly.com/api/v1/book/course123/chapter/part2.html']})
PAGES['https://learning.oreilly.com/api/v1/book/empty123/']=j({'title':'Empty'})
# francetv
PAGES['https://cdn.example.com/fr/master.m3u8']=M3U8
PAGES['https://token.example.com/sign']=j({'url':'https://cdn.example.com/fr/master.m3u8'})
PAGES['https://www.france.tv/show/episode.html']='<script>self.__next_f.push([1,"a:{\\"options\\": {\\"id\\": \\"vid123\\"}}\\n"])</script>'
PAGES['https://www.franceinfo.fr/article1']='<iframe src="https://www.dailymotion.com/embed/video/x123abc"></iframe><iframe src="https://www.dailymotion.com/embed/video/x456def"></iframe>'
PAGES['https://www.franceinfo.fr/article2']='<button data-cy="francetv-player-wrapper" id="vid456"></button>'
# weibo
WB={'id':123456,'mblogid':'AbCdEf','text_raw':'Weibo text','attitudes_count':10,'reposts_count':2,
 'user':{'screen_name':'Alice','id':999,'profile_url':'/u/999'},
 'page_info':{'page_pic':'https://cdn.example.com/wb.jpg','media_info':{'video_title':'Weibo Title','duration':60,'video_publish_time':1700000000,'online_users_number':500,
  'playback_list':[{'play_info':{'url':'https://cdn.example.com/wb720.mp4','quality_desc':'720p','label':'720','mime':'video/mp4','bitrate':1500,'video_codecs':'avc1','fps':30,'width':1280,'height':720,'size':12345,'audio_codecs':'mp4a','audio_sample_rate':48000,'audio_channels':2}}]}},
 'topic_struct':[{'topic_title':'topic1'}]}
PAGES['https://weibo.com/tv/api/component']=j({'data':{'Component_Play_Playinfo':{'mid':'AbCdEf'}}})
# abema
PAGES['https://api.abema.io/v1/users']=j({'token':'PLACEHOLDER'})
PAGES['https://abema.tv/video/episode/ep123']='<link rel="canonical" href="https://abema.tv/video/episode/ep123_s1_p2"><meta property="og:image" content="https://cdn.example.com/abema.jpg?x=1"><span class="x EpisodeTitleBlock__title">Abema Ep</span><p class="com-video-EpisodeDetailsBlock__content"><span class="y">Abema Desc</span></p><div'
PAGES['https://api.abema.io/v1/video/programs/ep123']=j({'label':{'free':True},'series':{'title':'Abema Series'},'season':{'name':'Season 1','sequence':1},'episode':{'number':2,'title':'Abema Ep','content':'Abema Desc'}})
PAGES['https://vod-abematv.akamaized.net/program/ep123/playlist.m3u8']=M3U8S
PAGES['https://abema.tv/now-on-air/news-global']='<meta property="og:image" content="https://cdn.example.com/live.jpg">'
PAGES['https://api.abema.io/v1/channels']=j({'channels':[{'id':'news-global','playback':{'hls':'https://cdn.example.com/abema/live.m3u8'}}]})
PAGES['https://cdn.example.com/abema/live.m3u8']=M3U8S
PAGES['https://api.abema.io/v1/timetable/dataSet']=j({'slots':[{'channelId':'news-global','startAt':0,'endAt':99999999999,'title':'Live Title'}]})
PAGES['https://api.abema.io/v1/video/series/title123']=j({'version':'v1','title':'Title Series','content':'Series Desc'})
# archiveorg
PAGES['https://archive.org/embed/item123']='<play-av playlist=\'[{"orig": "movie.mp4", "artist": "Artist", "title": "Movie", "tracks": [{"kind": "subtitles", "label": "en", "file": "/download/item123/en.vtt"}]}]\'></play-av>'
PAGES['https://archive.org/metadata/item123']=j({'metadata':{'identifier':'item123','title':'Archive Title','description':'<b>Archive</b> Desc','uploader':'up@example.com','creator':['Creator1'],'licenseurl':'https://example.com/license','date':'2020-01-02','publicdate':'2020-01-03 04:05:06','venue':'Venue','year':'2020'},
 'files':[{'name':'movie.mp4','title':'Movie File','description':'File Desc','length':'1:02:03','track':'1','album':'Album','disc':'1','year':'2020','format':'MPEG4','width':'1280','height':'720','size':'12345','source':'original'},
          {'name':'movie_720.mp4','original':'movie.mp4','format':'h.264','width':'1280','height':'720','size':'9999','source':'derivative'},
          {'name':'thumb.jpg','original':'movie.mp4','format':'Thumbnail','width':'160','size':'111'},
          {'name':'private.mp4','original':'movie.mp4','format':'MPEG4','private':True}],
 'reviews':[{'review_id':'r1','reviewer':'Bob','reviewtitle':'Great','reviewbody':'Nice','createdate':'2020-02-03 04:05:06'}]})
PAGES['https://web.archive.org/__wb/videoinfo']=j({'formats':[{'url':'https://rr.example.com/videoplayback?itag=22&clen=12345','ext':'mp4'}]})
PAGES['https://web.archive.org/cdx/search/cdx']=j([['original','mimetype','length','timestamp'],['http://i.ytimg.com/vi/abcdefghijk/default.jpg','image/jpeg','1111','20200101000000']])
# cbs
PAGES['https://can.cbs.com/thunder/player/videoPlayerService.php']='<?xml version="1.0"?><items><item><videoTitle>CBS Title</videoTitle><seriesTitle>CBS Series</seriesTitle><seasonNumber>2</seasonNumber><episodeNumber>3</episodeNumber><videoLength>1800000</videoLength><previewImageURL>https://cdn.example.com/cbs.jpg</previewImageURL><assetType>HLS</assetType></item><item><assetType>DASH_CENC</assetType></item></items>'
PAGES['https://link.theplatform.com/s/dJ5BDC/media/guid/2198311517/cbs123']=j({'title':'TP Title','description':'TP Desc','defaultThumbnailUrl':'https://cdn.example.com/tp.jpg','duration':1800000,'pubDate':1700000000000,'billingCode':'CBS','author':'Author','categories':[{'label':'category','name':'Drama'}],'keywords':'tag1; tag2','ratings':[{'rating':'TV-14'}],'captions':[{'src':'https://cdn.example.com/cap.vtt','lang':'en','type':'text/vtt'}]})
# SMIL served for same base when format=SMIL (handler below)
SMIL='<?xml version="1.0"?><smil xmlns="http://www.w3.org/2005/SMIL21/Language"><head><meta base="https://cdn.example.com/cbs/"/></head><body><video src="movie.mp4" system-bitrate="800000" width="640" height="360"/><param name="webVTTCaptionURL" value="https://cdn.example.com/cbs/en.vtt"/></body></smil>'
PAGES['https://www.paramountpressexpress.com/cbs/shows/video/']='<script>video_id = "12345", token = "PLACEHOLDER";</script><div id="vcbrightcoveplayer" data-account="999" data-player="player1" data-embed="default"></div>'
# douyu
PAGES['https://www.douyu.com/12345']='<script>$ROOM.room_id = 12345; $ROOM.show_status = 1; function ub98484234(){}</script>'
PAGES['http://www.douyutv.com/api/v1/room/12345']=j({'data':{'show_status':'1','url':'/alice','room_name':'Live &amp; Title','show_details':'Live Desc','nickname':'Alice','room_src':'https://cdn.example.com/room.jpg'}})
PAGES['https://v.douyu.com/show/abc123']='<script>window.$DATA = {"ROOM": {"point_id": "point1"}, "DATA": {"content": {"title": "Show Title", "author": "Alice", "up_id": 999, "video_duration": 120, "video_pic": "https://cdn.example.com/show.jpg", "create_time": 1700000000, "view_num": 5000}, "videoTag": [{"tagName": "game"}]}};</script><script>function ub98484234(){}</script>'
PAGES['https://v.douyu.com/api/stream/getStreamUrl']=j({'data':{'thumb_video':{'super':{'url':'https://cdn.example.com/show-super.mp4'},'high':{'url':'https://cdn.example.com/show-high.m3u8'},'normal':{}}}})

LOG=[]
class Resp:
    def __init__(s,content,url,headers=None): s._io=io.BytesIO(content.encode()); s.url=url; s.headers=headers or {}
    def read(s,n=-1): return s._io.read(n)
    def close(s): pass
def handler(url,data,headers,query):
    b=base(url); q=query or {}
    if b=='https://k7.ftven.fr/videos/vid123':
        if q.get('device_type')=='desktop':
            return j({'video':{'url':'https://cdn.example.com/fr/orig.m3u8','format':'hls','duration':1800,'is_live':False,'spritesheets':['https://cdn.example.com/sheet1.jpg'],'token':{'akamai':'https://token.example.com/sign'}},
                      'meta':{'title':'France Title','pre_title':'S2 E3','additional_title':'Ep Sub','image_url':'https://cdn.example.com/fr.jpg','broadcasted_at':'2024-01-02T03:04:05Z'}})
        return j({'code':2015,'message':'DRM'})
    if b=='https://weibo.com/ajax/statuses/show':
        if q.get('id')=='MixId': return j({'mix_media_info':{'items':[{'type':'video','data':{'object_id':'111','media_info':WB['page_info']['media_info']}},{'type':'pic','data':{}}]}})
        return j(WB)
    if b=='https://weibo.com/ajax/profile/getWaterFallContent':
        if str(q.get('cursor'))=='0': return j({'data':{'list':[WB],'next_cursor':123}})
        return j({'data':{'list':[dict(WB,id=654321)],'next_cursor':-1}})
    if b=='https://api.abema.io/v1/video/series/title123/programs':
        if str(q.get('offset'))=='0': return j({'programs':[{'id':'ep123'},{'id':'ep124'}]})
        return j({'programs':[]})
    if b.startswith('https://web.archive.org/web/') and 'youtube.com/watch' in url:
        return '<html><head><title>Archived YT Title - YouTube</title><meta name="description" content="YT Desc"></head><body><script>var ytInitialPlayerResponse = {"videoDetails": {"title": "Archived YT Title", "lengthSeconds": "123", "author": "Alice", "channelId": "UC123", "shortDescription": "YT Desc"}};</script></body></html>'
    if b=='https://link.theplatform.com/s/dJ5BDC/media/guid/2198311517/cbs123' and q.get('format')=='SMIL': return SMIL
    if b=='https://www.douyu.com/lapi/live/getH5Play/12345':
        rate=0
        if data:
            m=re.search(r'rate=(\d+)',data.decode() if isinstance(data,bytes) else data)
            if m: rate=int(m.group(1))
        return j({'data':{'rate':rate,'rtmp_url':'https://cdn.example.com/douyu/','rtmp_live':f'live{rate}.m3u8','multirates':[{'rate':0,'name':'Original','bit':2000},{'rate':2,'name':'HD','bit':1000}]}})
    return PAGES.get(b)
def fake_request(self,url_or_request,video_id,note=None,errnote=None,fatal=True,data=None,headers=None,query=None,expected_status=None,impersonate=None,require_impersonation=False):
    url=url_or_request.url if hasattr(url_or_request,'url') else url_or_request
    if data is None and hasattr(url_or_request,'data'): data=url_or_request.data
    content=handler(url,data,headers,query)
    def scrub(s):
        s=str(s)
        s=re.sub(r'("deviceId": ")[^"]+','\\1PLACEHOLDER',s); s=re.sub(r'("applicationKeySecret": ")[^"]+','\\1PLACEHOLDER',s)
        s=re.sub(r'([?&]auth=)[^&\s]+','\\1PLACEHOLDER',s); s=re.sub(r'(token = ")[^"]+','\\1PLACEHOLDER',s)
        return s
    hdrs={k:('PLACEHOLDER' if k.lower()=='authorization' else v) for k,v in (headers or {}).items()}
    q={k:('PLACEHOLDER' if k=='auth' else v) for k,v in (query or {}).items()}
    LOG.append((scrub(url),scrub(data) if data else None,hdrs,q))
    if content is None:
        if fatal:
            from yt_dlp.utils import ExtractorError; raise ExtractorError(f'Unable to download webpage: {url}')
        return False
    return Resp(content,url,{'Content-Length':'12345'})
InfoExtractor._request_webpage=fake_request
InfoExtractor._get_cookies=lambda self,url: {}
DouyuBaseIE._calc_sign=lambda self,sign_func,video_id,a: {'sign':'PLACEHOLDER'}
class FakeYDL:
    class Styles: EMPHASIS=''
    def __init__(s,params=None): s.params=params or {}
    def report_warning(s,m,*a,**k): print('WARN',m)
    def to_screen(s,m,*a,**k): print('SCREEN',m)
    def write_debug(s,m,*a,**k): pass
    def deprecation_warning(s,m,*a,**k): pass
    def _format_err(s,m,*a,**k): return str(m)
    class _RD:
        def add_handler(s,h): pass
    _request_director=_RD()
def dump(o):
    if isinstance(o,dict): return {k:dump(v) for k,v in o.items()}
    if isinstance(o,(list,tuple)): return [dump(x) for x in o]
    if type(o).__name__=='OnDemandPagedList': return [dump(x) for x in list(o)]
    if hasattr(o,'__iter__') and not isinstance(o,(str,bytes)): return [dump(x) for x in list(o)]
    return o
CASES={
 'safari_ref':(SafariIE,'https://learning.oreilly.com/videos/course-name/course123/ref-123',{}),
 'safari_page':(SafariIE,'https://learning.oreilly.com/library/view/course-name/course123/part1.html',{}),
 'safari_api':(SafariApiIE,'https://learning.oreilly.com/api/v1/book/course123/chapter/part1.html',{}),
 'safari_course':(SafariCourseIE,'https://learning.oreilly.com/library/view/course-name/course123',{}),
 'safari_empty':(SafariCourseIE,'https://learning.oreilly.com/library/view/course-name/empty123',{}),
 'francetv':(FranceTVIE,'francetv:vid123',{}),
 'francetv_site':(FranceTVSiteIE,'https://www.france.tv/show/episode.html',{}),
 'franceinfo_dm':(FranceTVInfoIE,'https://www.franceinfo.fr/article1',{}),
 'franceinfo_player':(FranceTVInfoIE,'https://www.franceinfo.fr/article2',{}),
 'weibo':(WeiboIE,'https://weibo.com/999/AbCdEf',{}),
 'weibo_mix':(WeiboIE,'https://weibo.com/999/MixId',{}),
 'weibo_video':(WeiboVideoIE,'https://weibo.com/tv/show/123456:0123456789abcdef0123456789abcdef',{}),
 'weibo_user':(WeiboUserIE,'https://weibo.com/u/999',{}),
 'weibo_user_single':(WeiboUserIE,'https://weibo.com/u/999?tabtype=newVideo&layerid=AbCdEf',{'noplaylist':True}),
 'abema_episode':(AbemaTVIE,'https://abema.tv/video/episode/ep123',{}),
 'abema_live':(AbemaTVIE,'https://abema.tv/now-on-air/news-global',{}),
 'abema_title':(AbemaTVTitleIE,'https://abema.tv/video/title/title123',{}),
 'archiveorg':(ArchiveOrgIE,'https://archive.org/details/item123',{}),
 'archiveorg_entry':(ArchiveOrgIE,'https://archive.org/details/item123/movie.mp4',{}),
 'ytarchive':(YoutubeWebArchiveIE,'ytarchive:abcdefghijk',{}),
 'cbs':(CBSIE,'https://www.cbs.com/shows/show/video/cbs123/',{}),
 'paramount_yt':(ParamountPressExpressIE,'https://www.paramountpressexpress.com/cbs/shows/yt-video/?watch=abcdefghijk',{}),
 'paramount_bc':(ParamountPressExpressIE,'https://www.paramountpressexpress.com/cbs/shows/video/?watch=abc123',{}),
 'douyu_live':(DouyuTVIE,'https://www.douyu.com/12345',{}),
 'douyu_show':(DouyuShowIE,'https://v.douyu.com/show/abc123',{}),
}
MATCHING=[(SafariIE,'https://learning.oreilly.com/videos/a/b/ref-1'),(SafariApiIE,'https://learning.oreilly.com/api/v1/book/c/chapter/p.html'),(SafariCourseIE,'https://learning.oreilly.com/library/view/a/course123'),(SafariCourseIE,'https://learning.oreilly.com/library/view/a/course123/part1.html'),(FranceTVIE,'francetv:vid123'),(FranceTVSiteIE,'https://www.france.tv/a/b.html'),(FranceTVInfoIE,'https://www.franceinfo.fr/article1'),(WeiboIE,'https://weibo.com/999/AbCdEf'),(WeiboVideoIE,'https://weibo.com/tv/show/123456:0123456789abcdef0123456789abcdef'),(WeiboUserIE,'https://weibo.com/u/999'),(AbemaTVIE,'https://abema.tv/video/episode/ep123'),(AbemaTVTitleIE,'https://abema.tv/video/title/title123'),(ArchiveOrgIE,'https://archive.org/details/item123'),(YoutubeWebArchiveIE,'ytarchive:abcdefghijk'),(CBSIE,'https://www.cbs.com/shows/show/video/cbs123/'),(ParamountPressExpressIE,'https://www.paramountpressexpress.com/cbs/shows/video/?watch=abc123'),(DouyuTVIE,'https://www.douyu.com/12345'),(DouyuShowIE,'https://v.douyu.com/show/abc123'),(CBSIE,'https://example.com/')]
def main():
    for name in (sys.argv[1:] or list(CASES)):
        cls,url,params=CASES[name]; LOG.clear()
        # reset abema class state
        from yt_dlp.extractor.abematv import AbemaTVBaseIE
        AbemaTVBaseIE._USERTOKEN=None; AbemaTVBaseIE._DEVICE_ID=None; AbemaTVBaseIE._MEDIATOKEN=None
        AbemaTVIE._TIMETABLE=None
        ie=cls(FakeYDL(params))
        print(f'=== {name} ({cls.__name__}) suitable={cls.suitable(url)} ie_key={cls.ie_key()} working={cls.working()}')
        try: print(json.dumps(dump(ie._real_extract(url)),ensure_ascii=False,default=str))
        except Exception as e: print(f'ERROR {type(e).__name__}: {e}')
        for r in LOG: print('REQ',r)
    if not sys.argv[1:]:
        print('=== matching ===')
        for cls,url in MATCHING: print(cls.__name__,cls.suitable(url),url)
if __name__=='__main__': main()
