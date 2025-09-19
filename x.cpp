// crawler.cpp
// Simple BFS web crawler in C++ using libcurl.
// Build: g++ crawler.cpp -o crawler -std=c++17 -lcurl

#include <curl/curl.h>
#include <iostream>
#include <string>
#include <queue>
#include <unordered_set>
#include <regex>
#include <mutex>
#include <chrono>
#include <thread>

static size_t WriteCallback(void* contents, size_t size, size_t nmemb, void* userp) {
    size_t realSize = size * nmemb;
    std::string* mem = static_cast<std::string*>(userp);
    mem->append(static_cast<char*>(contents), realSize);
    return realSize;
}

std::string fetch_url(const std::string& url, long timeout_seconds = 10) {
    CURL* curl = curl_easy_init();
    std::string response;
    if (!curl) return response;

    curl_easy_setopt(curl, CURLOPT_URL, url.c_str());
    curl_easy_setopt(curl, CURLOPT_WRITEFUNCTION, WriteCallback);
    curl_easy_setopt(curl, CURLOPT_WRITEDATA, &response);
    curl_easy_setopt(curl, CURLOPT_USERAGENT, "SimpleCppCrawler/1.0");
    curl_easy_setopt(curl, CURLOPT_FOLLOWLOCATION, 1L);
    curl_easy_setopt(curl, CURLOPT_TIMEOUT, timeout_seconds);
    curl_easy_setopt(curl, CURLOPT_FAILONERROR, 1L); // treat 4xx/5xx as errors

    CURLcode res = curl_easy_perform(curl);
    if (res != CURLE_OK) {
        // Uncomment for debug:
        // std::cerr << "curl error: " << curl_easy_strerror(res) << " for " << url << std::endl;
    }

    curl_easy_cleanup(curl);
    return response;
}

// Basic URL normalization: remove fragment, handle simple relative -> absolute combining for hrefs
std::string normalize_url(const std::string& base, const std::string& link) {
    if (link.empty()) return "";

    // If absolute http(s) link, return as-is (remove fragments)
    std::regex abs_re(R"(^\s*(https?://[^#\s]+))", std::regex::icase);
    std::smatch m;
    if (std::regex_search(link, m, abs_re)) {
        return m[1].str();
    }

    // Skip javascript:, mailto:, tel:
    if (link.rfind("javascript:", 0) == 0 ||
        link.rfind("mailto:", 0) == 0 ||
        link.rfind("tel:", 0) == 0) return "";

    // Build absolute URL from base (very simple)
    // If link starts with '/', append to scheme+host of base
    std::regex base_re(R"(^(https?://[^/]+))", std::regex::icase);
    if (std::regex_search(base, m, base_re)) {
        std::string root = m[1].str();
        if (link[0] == '/') {
            return root + link;
        } else {
            // remove trailing filename from base (keep trailing '/')
            std::string base_prefix = base;
            size_t pos = base_prefix.rfind('/');
            if (pos != std::string::npos) base_prefix = base_prefix.substr(0, pos + 1);
            return base_prefix + link;
        }
    }
    return "";
}

std::string get_host(const std::string& url) {
    std::regex host_re(R"(^(?:https?://)?([^/ :]+))", std::regex::icase);
    std::smatch m;
    if (std::regex_search(url, m, host_re)) {
        return m[1].str();
    }
    return "";
}

std::vector<std::string> extract_links(const std::string& html) {
    std::vector<std::string> links;
    // Very simple regex to capture href="..."/href='...' and <a ... href=...>
    std::regex href_re(R"((?i)href\s*=\s*(['"])(.*?)\1)");
    auto begin = std::sregex_iterator(html.begin(), html.end(), href_re);
    auto end = std::sregex_iterator();
    for (auto i = begin; i != end; ++i) {
        std::smatch m = *i;
        std::string url = m[2].str();
        if (!url.empty()) links.push_back(url);
    }

    // Also catch unquoted hrefs (rare)
    std::regex href_unq_re(R"((?i)href\s*=\s*([^ \t\r\n>]+))");
    begin = std::sregex_iterator(html.begin(), html.end(), href_unq_re);
    for (auto i = begin; i != end; ++i) {
        std::smatch m = *i;
        std::string url = m[1].str();
        // strip trailing > or slashes
        if (!url.empty() && url.front() != '"' && url.front() != '\'') links.push_back(url);
    }
    return links;
}

int main(int argc, char** argv) {
    if (argc < 2) {
        std::cout << "Usage: " << argv[0] << " <start-url> [max-pages] [max-depth]\n";
        return 1;
    }

    std::string start = argv[1];
    int max_pages = (argc >= 3) ? std::stoi(argv[2]) : 100;
    int max_depth = (argc >= 4) ? std::stoi(argv[3]) : 3;

    std::queue<std::pair<std::string,int>> q;
    std::unordered_set<std::string> visited;
    std::mutex visit_mutex;

    std::string start_host = get_host(start);
    q.push({start, 0});
    visited.insert(start);

    curl_global_init(CURL_GLOBAL_DEFAULT);

    int pages_crawled = 0;
    while (!q.empty() && pages_crawled < max_pages) {
        auto cur = q.front(); q.pop();
        std::string url = cur.first;
        int depth = cur.second;

        std::cout << "[" << pages_crawled+1 << "] Fetching: " << url << " (depth " << depth << ")\n";
        std::string html = fetch_url(url);

        ++pages_crawled;

        if (depth >= max_depth) continue;

        auto raw_links = extract_links(html);
        for (const auto& raw : raw_links) {
            std::string abs = normalize_url(url, raw);
            if (abs.empty()) continue;

            // remove fragment part
            size_t frag = abs.find('#');
            if (frag != std::string::npos) abs = abs.substr(0, frag);

            // restrict to same host (politeness)
            if (get_host(abs) != start_host) continue;

            std::lock_guard<std::mutex> lock(visit_mutex);
            if (visited.find(abs) == visited.end()) {
                visited.insert(abs);
                q.push({abs, depth + 1});
            }
        }

        // politeness: small delay
        std::this_thread::sleep_for(std::chrono::milliseconds(250));
    }

    curl_global_cleanup();
    std::cout << "Crawl finished. Pages crawled: " << pages_crawled << "\n";
    return 0;
}
