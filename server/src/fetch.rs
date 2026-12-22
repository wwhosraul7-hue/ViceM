use std::io::{Read, Write};
use std::process::Stdio;
use std::sync::atomic::{AtomicI64, AtomicUsize, Ordering};
use std::sync::mpsc::{channel, Receiver, Sender};
use std::sync::{Arc, Mutex};

pub const MAX_WORKERS: usize = 8;
pub const MAX_WAITING: usize = 256;
pub const MAX_BODY: u64 = 16 << 20;
pub const TIMEOUT_SECS: u32 = 30;

#[derive(Debug, Clone, PartialEq, Default)]
pub struct Request {
    pub url: String,
    pub method: String,
    pub body: Vec<u8>,
    pub headers: Vec<(String, String)>,
    pub follow: bool,
    /// Over IPv4 only (the Discord pass: resources.vimp.app checks the address a server asks from, docs/DISCORD.md).
    pub ipv4: bool,
    /// The most a request may take, in seconds; 0: TIMEOUT_SECS.
    pub timeout_secs: u32,
}

#[derive(Debug, Clone, PartialEq, Default)]
pub struct Response {
    pub status: u16,
    pub body: Option<Vec<u8>>,
    pub headers: Vec<(String, String)>,
    pub error: Option<String>,
}

#[derive(Debug)]
pub struct Done {
    pub token: i64,
    pub res: String,
    pub response: Response,
}

struct Job {
    token: i64,
    res: String,
    req: Request,
}

pub struct Fetcher {
    jobs: Sender<Job>,
    queue: Arc<Mutex<Receiver<Job>>>,
    done_tx: Sender<Done>,
    done: Mutex<Receiver<Done>>,
    next: AtomicI64,
    workers: AtomicUsize,
    waiting: Arc<AtomicUsize>,
}

impl Default for Fetcher {
    fn default() -> Self {
        Self::new()
    }
}

impl Fetcher {
    pub fn new() -> Fetcher {
        let (jobs, queue) = channel();
        let (done_tx, done) = channel();
        Fetcher {
            jobs,
            queue: Arc::new(Mutex::new(queue)),
            done_tx,
            done: Mutex::new(done),
            next: AtomicI64::new(1),
            workers: AtomicUsize::new(0),
            waiting: Arc::new(AtomicUsize::new(0)),
        }
    }

    pub fn submit(&self, res: &str, mut req: Request) -> i64 {
        if !valid_url(&req.url) || !valid_method(&req.method) {
            return -1;
        }
        req.method = req.method.to_ascii_uppercase();
        req.headers.retain(|(k, v)| valid_header(k, v));
        if self.waiting.fetch_add(1, Ordering::SeqCst) >= MAX_WAITING {
            self.waiting.fetch_sub(1, Ordering::SeqCst);
            return -1;
        }
        let token = self.next.fetch_add(1, Ordering::SeqCst);
        let workers = self.workers.load(Ordering::SeqCst);
        if workers < MAX_WORKERS && workers < self.waiting.load(Ordering::SeqCst) {
            self.workers.fetch_add(1, Ordering::SeqCst);
            let (queue, done, waiting) = (self.queue.clone(), self.done_tx.clone(), self.waiting.clone());
            let spawned = std::thread::Builder::new().name("vimp-http".into()).spawn(move || work(queue, done, waiting));
            if spawned.is_err() {
                self.workers.fetch_sub(1, Ordering::SeqCst);
            }
        }
        if self.workers.load(Ordering::SeqCst) == 0 || self.jobs.send(Job { token, res: res.to_string(), req }).is_err() {
            self.waiting.fetch_sub(1, Ordering::SeqCst);
            return -1;
        }
        token
    }

    pub fn take(&self) -> Vec<Done> {
        self.done.lock().unwrap().try_iter().collect()
    }

    pub fn waiting(&self) -> usize {
        self.waiting.load(Ordering::SeqCst)
    }
}

fn work(queue: Arc<Mutex<Receiver<Job>>>, done: Sender<Done>, waiting: Arc<AtomicUsize>) {
    loop {
        let job = queue.lock().unwrap().recv();
        let Ok(job) = job else { return };
        let response = run(&job.req);
        waiting.fetch_sub(1, Ordering::SeqCst);
        if done.send(Done { token: job.token, res: job.res, response }).is_err() {
            return;
        }
    }
}

pub fn valid_url(url: &str) -> bool {
    let u = url.to_ascii_lowercase();
    (u.starts_with("https://") || u.starts_with("http://")) && u.len() > 8 && u.len() <= 8192 && !u.chars().any(|c| c.is_whitespace() || c.is_control())
}

pub fn valid_method(m: &str) -> bool {
    !m.is_empty() && m.len() <= 16 && m.bytes().all(|b| b.is_ascii_alphabetic())
}

pub fn valid_header(name: &str, value: &str) -> bool {
    !name.is_empty()
        && name.len() <= 256
        && name.bytes().all(|b| b.is_ascii_graphic() && b != b':')
        && value.len() <= 8192
        && !value.bytes().any(|b| b == b'\r' || b == b'\n' || b == 0)
}

fn failed(why: impl Into<String>) -> Response {
    Response { status: 0, body: None, headers: Vec::new(), error: Some(why.into()) }
}

pub fn run(req: &Request) -> Response {
    let method = req.method.to_ascii_uppercase();
    let send_body = method == "POST" || (method != "HEAD" && !req.body.is_empty());
    let mut c = crate::master::curl();
    c.args(["-q", "-sS", "--proto", "=https,http", "--proto-redir", "=https,http", "-D", "-"])
        .args(["--max-time", &(if req.timeout_secs > 0 { req.timeout_secs.min(TIMEOUT_SECS) } else { TIMEOUT_SECS }).to_string()])
        .args(["--connect-timeout", "10", "--max-filesize", &MAX_BODY.to_string()]);
    if req.ipv4 {
        c.arg("-4");
    }
    if req.follow {
        c.args(["-L", "--max-redirs", "10"]);
    }
    match method.as_str() {
        "HEAD" => {
            c.arg("--head");
        }
        "POST" => {}
        "GET" if !send_body => {}
        m => {
            c.args(["-X", m]);
        }
    }
    if send_body {
        c.args(["--data-binary", "@-"]);
    }
    for (k, v) in &req.headers {
        c.arg("-H").arg(format!("{k}: {v}"));
    }
    c.arg("--url").arg(&req.url);
    c.stdin(if send_body { Stdio::piped() } else { Stdio::null() }).stdout(Stdio::piped()).stderr(Stdio::piped());
    let mut child = match c.spawn() {
        Ok(child) => child,
        Err(e) => return failed(format!("cannot run curl ({e})")),
    };
    if let Some(mut stdin) = child.stdin.take() {
        let _ = stdin.write_all(&req.body);
    }
    let errors = child.stderr.take().map(|mut e| {
        std::thread::spawn(move || {
            let mut s = String::new();
            let _ = e.read_to_string(&mut s);
            s
        })
    });
    let limit = MAX_BODY + 65536;
    let mut out = Vec::new();
    if let Some(stdout) = child.stdout.take() {
        let _ = stdout.take(limit + 1).read_to_end(&mut out);
    }
    if out.len() as u64 > limit {
        let _ = child.kill();
        let _ = child.wait();
        return failed("the answer is larger than 16 MiB");
    }
    let status = child.wait();
    let errors = errors.and_then(|t| t.join().ok()).unwrap_or_default();
    match status {
        Ok(s) if s.success() => parse(&out, req.follow),
        Ok(_) => failed(errors.trim().trim_start_matches("curl: ").to_string()),
        Err(e) => failed(format!("curl: {e}")),
    }
}

fn find(hay: &[u8], needle: &[u8]) -> Option<usize> {
    hay.windows(needle.len()).position(|w| w == needle)
}

pub fn parse(out: &[u8], follow: bool) -> Response {
    let mut rest = out;
    let mut status = 0u16;
    let mut headers = Vec::new();
    while rest.starts_with(b"HTTP/") {
        let (head, after) = match find(rest, b"\r\n\r\n") {
            Some(i) => (&rest[..i], &rest[i + 4..]),
            None => (rest, &rest[rest.len()..]),
        };
        let text = String::from_utf8_lossy(head);
        let mut lines = text.split("\r\n");
        status = lines.next().and_then(|l| l.split_whitespace().nth(1)).and_then(|s| s.parse().ok()).unwrap_or(0);
        headers = lines.filter_map(|l| l.split_once(':')).map(|(k, v)| (k.trim().to_string(), v.trim().to_string())).collect();
        rest = after;
        let another = (100..200).contains(&status) || (follow && (300..400).contains(&status));
        if !another || !rest.starts_with(b"HTTP/") {
            break;
        }
    }
    if status >= 400 {
        let error = if rest.is_empty() { format!("HTTP {status}") } else { String::from_utf8_lossy(rest).into_owned() };
        Response { status, body: None, headers, error: Some(error) }
    } else {
        Response { status, body: Some(rest.to_vec()), headers, error: None }
    }
}

#[cfg(test)]
mod tests {
    use super::*;
    use std::io::BufRead;
    use std::net::TcpListener;
    use std::time::{Duration, Instant};

    #[test]
    fn an_answer_is_split_into_status_headers_and_body() {
        let r = parse(b"HTTP/1.1 100 Continue\r\n\r\nHTTP/1.1 200 OK\r\nContent-Type: text/plain\r\nX-A: 1\r\n\r\nhello", false);
        assert_eq!(r.status, 200);
        assert_eq!(r.body.as_deref(), Some(&b"hello"[..]));
        assert_eq!(r.headers, vec![("Content-Type".into(), "text/plain".into()), ("X-A".into(), "1".into())]);
        assert_eq!(r.error, None);
        let r = parse(b"HTTP/1.1 302 Found\r\nLocation: /b\r\n\r\nHTTP/2 204\r\nx-b: 2\r\n\r\n", true);
        assert_eq!((r.status, r.body.as_deref()), (204, Some(&b""[..])));
        assert_eq!(r.headers, vec![("x-b".into(), "2".into())]);
        let r = parse(b"HTTP/1.1 302 Found\r\nLocation: /b\r\n\r\n", false);
        assert_eq!(r.status, 302);
        let r = parse(b"HTTP/1.1 404 Not Found\r\n\r\n{\"message\":\"Unknown Webhook\"}", true);
        assert_eq!((r.status, r.body), (404, None));
        assert_eq!(r.error.as_deref(), Some("{\"message\":\"Unknown Webhook\"}"));
        assert_eq!(parse(b"HTTP/1.1 500 Oops\r\n\r\n", true).error.as_deref(), Some("HTTP 500"));
    }

    #[test]
    fn only_http_urls_plain_methods_and_clean_headers() {
        assert!(valid_url("https://discord.com/api/webhooks/1/x"));
        assert!(valid_url("HTTP://127.0.0.1:8080/"));
        for bad in ["file:///C:/Windows/win.ini", "ftp://x/y", "https://a b", "https://x\n-o", "-o x", "http://"] {
            assert!(!valid_url(bad), "{bad}");
        }
        assert!(valid_method("PATCH") && !valid_method("GET X") && !valid_method("") && !valid_method("-o"));
        assert!(valid_header("Content-Type", "application/json"));
        assert!(!valid_header("X-A", "1\r\nX-B: 2") && !valid_header("X:A", "1") && !valid_header("", "1") && !valid_header("A B", "1"));
        assert_eq!(Fetcher::new().submit("r", Request { url: "file:///x".into(), method: "GET".into(), ..Default::default() }), -1);
    }

    fn serve(n: usize) -> (u16, std::thread::JoinHandle<Vec<String>>) {
        let l = TcpListener::bind("127.0.0.1:0").unwrap();
        let port = l.local_addr().unwrap().port();
        let t = std::thread::spawn(move || {
            let mut seen = Vec::new();
            for _ in 0..n {
                let (s, _) = l.accept().unwrap();
                let mut r = std::io::BufReader::new(s.try_clone().unwrap());
                let mut first = String::new();
                r.read_line(&mut first).unwrap();
                let mut len = 0usize;
                let mut auth = String::new();
                loop {
                    let mut h = String::new();
                    r.read_line(&mut h).unwrap();
                    let h = h.trim_end().to_string();
                    if h.is_empty() {
                        break;
                    }
                    let lower = h.to_ascii_lowercase();
                    if let Some(v) = lower.strip_prefix("content-length:") {
                        len = v.trim().parse().unwrap();
                    }
                    if lower.starts_with("authorization:") {
                        auth = h.clone();
                    }
                }
                let mut body = vec![0u8; len];
                r.read_exact(&mut body).unwrap();
                let path = first.split_whitespace().nth(1).unwrap_or("").to_string();
                seen.push(format!("{} {} [{}] {}", first.split_whitespace().next().unwrap_or(""), path, auth, String::from_utf8_lossy(&body)));
                let mut s = s;
                let answer = match path.as_str() {
                    "/old" => "HTTP/1.1 301 Moved\r\nLocation: /new\r\nContent-Length: 0\r\nConnection: close\r\n\r\n".to_string(),
                    "/missing" => "HTTP/1.1 404 Not Found\r\nContent-Length: 7\r\nConnection: close\r\n\r\nno hook".to_string(),
                    _ => format!("HTTP/1.1 201 Created\r\nX-Echo: {}\r\nContent-Length: {}\r\nConnection: close\r\n\r\n{}", body.len(), body.len(), String::from_utf8_lossy(&body)),
                };
                s.write_all(answer.as_bytes()).unwrap();
            }
            seen
        });
        (port, t)
    }

    fn wait_for(f: &Fetcher, n: usize) -> Vec<Done> {
        let until = Instant::now() + Duration::from_secs(30);
        let mut got = Vec::new();
        while got.len() < n && Instant::now() < until {
            got.extend(f.take());
            std::thread::sleep(Duration::from_millis(20));
        }
        got.sort_by_key(|d| d.token);
        got
    }

    #[test]
    fn requests_run_off_the_caller_and_come_back_by_token() {
        let (port, server) = serve(3);
        let f = Fetcher::new();
        let base = format!("http://127.0.0.1:{port}");
        let post = Request {
            url: format!("{base}/hook"),
            method: "post".into(),
            body: br#"{"content":"Jean est mort"}"#.to_vec(),
            headers: vec![("Content-Type".into(), "application/json".into()), ("Authorization".into(), "Bot x".into()), ("Bad".into(), "a\r\nX: y".into())],
            follow: true,
            ..Default::default()
        };
        let a = f.submit("logs", post);
        let b = f.submit("logs", Request { url: format!("{base}/old"), method: "GET".into(), follow: true, ..Default::default() });
        assert!(a > 0 && b > a);
        let mut got = wait_for(&f, 2);
        assert_eq!(got.len(), 2);
        let first = got.remove(0);
        assert_eq!((first.token, first.res.as_str(), first.response.status), (a, "logs", 201));
        assert_eq!(first.response.body.as_deref(), Some(&br#"{"content":"Jean est mort"}"#[..]));
        assert!(first.response.headers.contains(&("X-Echo".into(), "27".into())), "{:?}", first.response.headers);
        assert_eq!((got[0].token, got[0].response.status), (b, 201));
        let mut seen = server.join().unwrap();
        let old = seen.iter().position(|s| s == "GET /old [] ").expect("/old asked");
        assert!(seen[old..].iter().any(|s| s == "GET /new [] "), "{seen:?}");
        seen.sort();
        assert_eq!(seen, ["GET /new [] ", "GET /old [] ", r#"POST /hook [Authorization: Bot x] {"content":"Jean est mort"}"#]);
        assert_eq!(f.waiting(), 0);
    }

    #[test]
    fn an_error_status_and_a_closed_port_say_why() {
        let (port, server) = serve(1);
        let f = Fetcher::new();
        let a = f.submit("logs", Request { url: format!("http://127.0.0.1:{port}/missing"), method: "DELETE".into(), follow: true, ..Default::default() });
        let closed = TcpListener::bind("127.0.0.1:0").unwrap().local_addr().unwrap().port();
        let b = f.submit("logs", Request { url: format!("http://127.0.0.2:{closed}/"), method: "GET".into(), follow: true, ..Default::default() });
        let got = wait_for(&f, 2);
        assert_eq!(got.len(), 2);
        assert_eq!((got[0].token, got[0].response.status, got[0].response.body.clone()), (a, 404, None));
        assert_eq!(got[0].response.error.as_deref(), Some("no hook"));
        assert_eq!((got[1].token, got[1].response.status, got[1].response.body.clone()), (b, 0, None));
        assert!(!got[1].response.error.clone().unwrap_or_default().is_empty());
        assert_eq!(server.join().unwrap(), vec!["DELETE /missing [] ".to_string()]);
    }
}
