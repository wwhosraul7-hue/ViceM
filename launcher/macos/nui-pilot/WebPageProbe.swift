// Hidden local fixture: no game, desktop capture, network or externally supplied URLs.
import AppKit
import SwiftUI
import WebKit
import Foundation

@available(macOS 26.0,*)
struct FixtureAssets: URLSchemeHandler {
    let origin: String
    let assets: [String:Data]
    func reply(for request: URLRequest) -> AsyncThrowingStream<URLSchemeTaskResult, any Error> {
        AsyncThrowingStream { result in
            guard let url=request.url, url.scheme=="vimppack", url.host==origin, url.port==nil,
                  url.user==nil, url.password==nil, url.query==nil, url.fragment==nil,
                  request.httpMethod=="GET", let bytes=assets[url.path] else {
                result.finish(throwing:URLError(.resourceUnavailable));return
            }
            let mime=["html":"text/html","css":"text/css","js":"text/javascript","ttf":"font/ttf"][url.pathExtension] ?? "application/octet-stream"
            let csp="""
            <meta http-equiv="Content-Security-Policy" content="default-src 'none'; script-src vimppack: 'unsafe-inline'; style-src vimppack: 'unsafe-inline'; img-src vimppack: data:; font-src vimppack:; connect-src 'none'; frame-src 'none'; base-uri 'none'; form-action 'none'">
            """
            let packaged=mime=="text/html" ? Data(csp.utf8)+bytes : bytes
            result.yield(.response(URLResponse(url:url,mimeType:mime,expectedContentLength:packaged.count,textEncodingName:nil)))
            result.yield(.data(packaged));result.finish()
        }
    }
}

@available(macOS 26.0,*)
struct LocalNavigation:WebPage.NavigationDeciding {
    let expected:URL
    func decidePolicy(for action:WebPage.NavigationAction,
                      preferences:inout WebPage.NavigationPreferences) async -> WKNavigationActionPolicy {
        action.request.url==expected && action.request.httpMethod=="GET" ? .allow : .cancel
    }
}

@available(macOS 26.0,*)
@MainActor final class FixturePage:NSObject, WKScriptMessageHandler {
    let resource:String
    let url:URL
    let page:WebPage
    let view:NSHostingView<AnyView>
    private(set) var calls:[(String,String)]=[]
    init(resource:String,assets:[String:Data],shim:String) {
        self.resource=resource
        url=URL(string:"vimppack://"+resource+"/html/index.html")!
        var config=WebPage.Configuration()
        config.websiteDataStore = .nonPersistent()
        config.urlSchemeHandlers[URLScheme("vimppack")!]=FixtureAssets(origin:resource,assets:assets)
        config.userContentController.addUserScript(WKUserScript(source:shim,injectionTime:.atDocumentStart,forMainFrameOnly:true))
        let controller=config.userContentController
        page=WebPage(configuration:config,navigationDecider:LocalNavigation(expected:url))
        view=NSHostingView(rootView:AnyView(WebView(page).webViewContentBackground(.hidden)))
        super.init()
        controller.add(self,name:"nui")
        view.frame=NSRect(x:0,y:0,width:1280,height:720)
        view.layoutSubtreeIfNeeded()
    }
    func load() async throws {
        for try await _ in page.load(url) {}
    }
    func eval(_ js:String, arguments:[String:Any]=[:]) async throws -> Any? {
        try await page.callJavaScript(js,arguments:arguments,contentWorld:.page)
    }
    func userContentController(_ c:WKUserContentController,didReceive msg:WKScriptMessage) {
        guard msg.name=="nui",msg.frameInfo.isMainFrame,msg.frameInfo.request.url==url,
              let item=msg.body as? [String:String],item["kind"]=="call",
              let id=item["id"],UInt32(id) != nil,
              let name=item["name"],["ready","trainerProbe","garageClose","garagePreview"].contains(name),
              let body=item["body"],body.utf8.count<=65536 else{return}
        calls.append((name,body))
        Task { _=try? await eval("window.__vimpreply(i,t)",arguments:["i":id,"t":"{\"ok\":true}"]) }
    }
    func wait(_ name:String) async throws -> String {
        for _ in 0..<80 {
            if let value=calls.first(where:{$0.0==name})?.1{return value}
            try await Task.sleep(nanoseconds:25_000_000)
        }
        throw ProbeError("missing "+resource+" callback: "+name)
    }
}

struct ProbeError:Error { let reason:String; init(_ reason:String){self.reason=reason} }
func require(_ condition:Bool,_ label:String) throws { if !condition{throw ProbeError(label)} }

@main struct DerbyWebPageProbe {
    @MainActor static func main() async {
        guard #available(macOS 26.0,*),CommandLine.arguments.count==3 else {exit(2)}
        NSApplication.shared.setActivationPolicy(.prohibited)
        let root=URL(fileURLWithPath:CommandLine.arguments[1],isDirectory:true).resolvingSymlinksInPath()
        do {
            let host=try String(contentsOfFile:CommandLine.arguments[2],encoding:.utf8)
            let split=host.components(separatedBy:"static let shim=#\"\"\"\n")
            guard split.count==2,let finish=split[1].range(of:"\n\"\"\"#") else { throw ProbeError("could not read shared Host shim") }
            let shim=String(split[1][..<finish.lowerBound])
            var files:[String:Data]=[:]
            for rel in ["index.html","app.js","style.css","fonts/BarlowCondensed-BlackItalic.ttf","fonts/BarlowCondensed-SemiBold.ttf"] {
                let path=root.appendingPathComponent(rel)
                try require(path.resolvingSymlinksInPath().path==path.path,"asset symlink")
                let bytes=try Data(contentsOf:path);try require(bytes.count<=4<<20,"oversized asset")
                files["/html/"+rel]=bytes
            }
            let derby=FixturePage(resource:"vimp-derby",assets:files,shim:shim)
            let trainer=FixturePage(resource:"vimp-trainer",assets:["/html/index.html":Data("<title>Trainer isolated control</title>".utf8)],shim:shim)
            try await derby.load()
            _=try await derby.wait("ready")
            let loadedFonts=try await derby.eval("""
            const fonts = (await Promise.all(['24px Derby','24px DerbyText'].map(font=>document.fonts.load(font)))).flat();
            return fonts.length===2 && fonts.every(font=>font.status==='loaded');
            """)
            try require(loadedFonts as? Bool==true,"unexpected Derby CSS or missing fonts")
            try await trainer.load()
            // Cross-resource top-level navigation is denied, in addition to the scheme handler.
            _=try await trainer.eval("location.assign(u)",arguments:["u":derby.url.absoluteString])
            try await Task.sleep(nanoseconds:100_000_000)
            let retained=try await trainer.eval("return location.href")
            try require(retained as? String==trainer.url.absoluteString,"navigation escaped Trainer")
            let trainerAck=try await trainer.eval("""
            const wrong = await fetch('https://vimp-derby/trainerProbe',{method:'POST'}).then(()=>false,()=>true);
            const cross = !(await fetch('vimppack://vimp-derby/html/index.html').then(()=>true,()=>false));
            const reply=await fetch('https://vimp-trainer/trainerProbe',{method:'POST',body:'{}'}).then(r=>r.json());
            return wrong && cross && reply.ok && GetParentResourceName()==='vimp-trainer';
            """)
            try require(trainerAck as? Bool==true,"Trainer isolation and same-origin callback")
            let open=try await derby.eval("""
            window.dispatchEvent(new MessageEvent('message',{data:{type:'garage',open:true,models:[{id:'dominatorbuggy',label:'Dominator Buggy'},{id:'montagne',label:'Vapid Montagne'}],selected:'dominatorbuggy',preview:'dominatorbuggy',previewStatus:'unavailable',previewRequest:0}}));
            return getComputedStyle(document.getElementById('garage')).display!=='none' && document.getElementById('garage-title').textContent.trim()==='Tu garaje.';
            """)
            try require(open as? Bool==true,"real Derby garage DOM did not open")
            _=try await derby.eval("document.getElementById('garage-next').click();")
            let body=try await derby.wait("garagePreview")
            let preview=try JSONSerialization.jsonObject(with:Data(body.utf8)) as? [String:Any]
            try require(preview?["id"] as? String=="montagne","wrong Derby vehicle callback")
            _=try await derby.eval("""
            document.dispatchEvent(new KeyboardEvent('keydown',{key:'Escape',bubbles:true}));
            document.dispatchEvent(new KeyboardEvent('keyup',{key:'Escape',bubbles:true}));
            """)
            _=try await derby.wait("garageClose")
            try require(trainer.calls.map(\.0)==["trainerProbe"],"Derby callback crossed origins")
            print("PASS: public SwiftUI WebView loaded unmodified Derby HTML/CSS/JS/fonts; hidden DOM opened garage; shared shim ready, preview and Esc callbacks; separate Trainer rejected cross-origin requests. No visible HUD or physical input tested.")
        } catch let error as ProbeError {fputs("FAIL: \(error.reason)\n",stderr);exit(1)}
        catch { fputs("FAIL: \(error)\n",stderr);exit(1) }
    }
}
