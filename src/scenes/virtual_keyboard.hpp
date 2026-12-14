#pragma once
#include "core/audio.hpp"
#include "core/input.hpp"
#include "gfx/renderer.hpp"
#include <algorithm>
#include <cctype>
#include <functional>
#include <string>
#include <vector>

class VirtualKeyboard {
public:
    struct Options {
        std::string title = "ENTER TEXT";
        std::string initialValue;
        int maxLength = 12;
        bool uppercaseOnly = false;
        bool allowSymbols = false;
        std::vector<std::string> logLines;
        std::function<void(const std::string&)> onChange;
        std::function<void(const std::string&)> onEnter;
        std::function<void()> onCancel;
    };

    bool isVisible() const { return visible_; }

    // The keyboard that was opened last and is still showing (drawn on the GamePad when one is connected)
    static VirtualKeyboard* current() { return (s_current_ && s_current_->visible_) ? s_current_ : nullptr; }

    // TV side while the GamePad hosts the keyboard: chat log, the text so far and a pointer to the GamePad
    void renderTvHint() const {
        float vw = static_cast<float>(g_gfx.viewWidth());
        float ox = g_gfx.menuOffsetX();
        g_gfx.fillRect(0.0f, 0.0f, vw, 270.0f, 0x0b0917, 0.85f);
        if (!opts_.logLines.empty()) {
            g_gfx.fillRect(ox + 26.0f, 14.0f, 308.0f, 52.0f, 0x100d24, 0.94f);
            g_gfx.strokeRect(ox + 26.0f, 14.0f, 308.0f, 52.0f, 1.0f, 0x5d4e9e);
            int start = std::max(0, static_cast<int>(opts_.logLines.size()) - 4);
            for (int i = start; i < static_cast<int>(opts_.logLines.size()); ++i) {
                g_gfx.drawText(ox + 32.0f, 22.0f + static_cast<float>(i - start) * 11.0f, opts_.logLines[i], 6.0f, 0xffffff, 0.0f, 0.5f, 296.0f);
            }
        }
        g_gfx.fillRect(ox + 26.0f, 88.0f, 308.0f, 94.0f, 0x181430, 0.98f);
        g_gfx.strokeRect(ox + 26.0f, 88.0f, 308.0f, 94.0f, 2.0f, 0x5d4e9e);
        g_gfx.drawText(ox + 180.0f, 102.0f, opts_.title, 8.0f, 0xf49ac1, 0.5f, 0.5f);
        g_gfx.fillRect(ox + 44.0f, 120.0f, 272.0f, 20.0f, 0x100d24, 1.0f);
        g_gfx.strokeRect(ox + 44.0f, 120.0f, 272.0f, 20.0f, 1.0f, 0xffe066);
        g_gfx.drawText(ox + 180.0f, 130.0f, value_ + (blinkOn_ ? "_" : " "), 8.0f, 0xffe066, 0.5f, 0.5f);
        g_gfx.drawText(ox + 180.0f, 158.0f, "TYPE ON THE GAMEPAD TOUCH SCREEN", 8.0f, 0x66ffd9, 0.5f, 0.5f, 290.0f);
        g_gfx.drawText(ox + 180.0f, 170.0f, "OR USE STICK + A  |  B: CANCEL", 6.0f, 0x7e71b8, 0.5f, 0.5f, 290.0f);
    }

    void renderGamepad() const {
        const float W = static_cast<float>(Renderer::GAMEPAD_W);
        bool hasLog = !opts_.logLines.empty();
        g_gfx.setScreenSpace();
        g_gfx.drawText(W * 0.5f, 10.0f, opts_.title, 8.0f, 0xf49ac1, 0.5f, 0.5f);
        if (hasLog) {
            int start = std::max(0, static_cast<int>(opts_.logLines.size()) - 3);
            for (int i = start; i < static_cast<int>(opts_.logLines.size()); ++i) {
                g_gfx.drawText(10.0f, 22.0f + static_cast<float>(i - start) * 8.0f, opts_.logLines[i], 6.0f, 0xb8a1ff, 0.0f, 0.5f, 407.0f);
            }
        }
        float inputY = hasLog ? 58.0f : 40.0f;
        g_gfx.fillRect(20.0f, inputY - 11.0f, W - 40.0f, 22.0f, 0x100d24, 1.0f);
        g_gfx.strokeRect(20.0f, inputY - 11.0f, W - 40.0f, 22.0f, 1.0f, 0xffe066);
        g_gfx.drawText(W * 0.5f, inputY, value_ + (blinkOn_ ? "_" : " "), 8.0f, 0xffe066, 0.5f, 0.5f);

        const auto& rows = getRows();
        for (int r = 0; r < static_cast<int>(rows.size()); ++r) {
            for (int c = 0; c < static_cast<int>(rows[r].size()); ++c) {
                float kx, ky, kw, kh;
                gpKeyRect(rows, r, c, kx, ky, kw, kh);
                bool focused = (r == row_ && c == col_);
                g_gfx.fillRect(kx, ky, kw, kh, focused ? 0x2e2459u : 0x100d24u, 1.0f);
                g_gfx.strokeRect(kx, ky, kw, kh, focused ? 2.0f : 1.0f, focused ? 0xffe066u : 0x4a3b7du);
                std::string lbl = rows[r][c];
                if (lbl.size() == 1 && std::isalpha(static_cast<unsigned char>(lbl[0])) && !shift_ && !opts_.uppercaseOnly) {
                    lbl[0] = static_cast<char>(std::tolower(static_cast<unsigned char>(lbl[0])));
                }
                uint32_t col = focused ? 0xffe066u : (lbl == "OK" ? 0x66ffd9u : (lbl == "CAN" ? 0xf49ac1u : 0xffffffu));
                g_gfx.drawText(kx + kw * 0.5f, ky + kh * 0.5f, lbl, 8.0f, col, 0.5f, 0.5f);
            }
        }
    }

    void open(const Options& opts) {
        opts_ = opts;
        value_ = opts.initialValue.substr(0, static_cast<size_t>(opts.maxLength));
        shift_ = opts.uppercaseOnly;
        row_ = 0;
        col_ = 0;
        visible_ = true;
        s_current_ = this;
        blinkMs_ = 0.0f;
        blinkOn_ = true;
    }

    void close() { visible_ = false; }

    void setLogLines(const std::vector<std::string>& lines) { opts_.logLines = lines; }

    void update(float deltaMs) {
        if (!visible_) return;
        blinkMs_ += deltaMs;
        if (blinkMs_ >= 420.0f) {
            blinkMs_ = 0.0f;
            blinkOn_ = !blinkOn_;
        }

        const auto& m = g_input.menu();
        const auto& rows = getRows();

        // GamePad touch screen: tap a key
        if (g_input.isGamePadConnected() && g_input.touch().pressed) {
            const auto& t = g_input.touch();
            for (int r = 0; r < static_cast<int>(rows.size()); ++r) {
                for (int c = 0; c < static_cast<int>(rows[r].size()); ++c) {
                    float kx, ky, kw, kh;
                    gpKeyRect(rows, r, c, kx, ky, kw, kh);
                    if (t.x >= kx && t.x <= kx + kw && t.y >= ky && t.y <= ky + kh) {
                        row_ = r;
                        col_ = c;
                        pressKey(rows[r][c]);
                        return;
                    }
                }
            }
        }

        if (m.back) {
            g_audio.playSfx(SfxId::Hit);
            visible_ = false;
            if (opts_.onCancel) opts_.onCancel();
            return;
        }

        if (m.nav != NavDir::None) {
            g_audio.playSfx(SfxId::Swing);
            int numRows = static_cast<int>(rows.size());
            if (m.nav == NavDir::Up) {
                row_ = (row_ - 1 + numRows) % numRows;
            } else if (m.nav == NavDir::Down) {
                row_ = (row_ + 1) % numRows;
            } else if (m.nav == NavDir::Left) {
                int cols = static_cast<int>(rows[row_].size());
                col_ = (col_ - 1 + cols) % cols;
            } else if (m.nav == NavDir::Right) {
                int cols = static_cast<int>(rows[row_].size());
                col_ = (col_ + 1) % cols;
            }
            int maxC = static_cast<int>(rows[row_].size()) - 1;
            if (col_ > maxC) col_ = maxC;
        }

        if (m.select) {
            const std::string& k = rows[row_][col_];
            pressKey(k);
        }
    }

    void render() const {
        if (!visible_) return;
        if (g_input.isGamePadConnected()) { renderTvHint(); return; }
        float vw = static_cast<float>(g_gfx.viewWidth());
        float ox = g_gfx.menuOffsetX();

        g_gfx.fillRect(0.0f, 0.0f, vw, 270.0f, 0x0b0917, 0.85f);

        bool hasLog = !opts_.logLines.empty();
        float panelY = hasLog ? 156.0f : 135.0f;
        float panelH = hasLog ? 174.0f : 158.0f;

        if (hasLog) {
            g_gfx.fillRect(ox + 26.0f, 14.0f, 308.0f, 52.0f, 0x100d24, 0.94f);
            g_gfx.strokeRect(ox + 26.0f, 14.0f, 308.0f, 52.0f, 1.0f, 0x5d4e9e);
            int start = std::max(0, static_cast<int>(opts_.logLines.size()) - 4);
            for (int i = start; i < static_cast<int>(opts_.logLines.size()); ++i) {
                float ly = 22.0f + static_cast<float>(i - start) * 11.0f;
                g_gfx.drawText(ox + 32.0f, ly, opts_.logLines[i], 6.0f, 0xffffff, 0.0f, 0.5f, 296.0f);
            }
        }

        g_gfx.fillRect(ox + 26.0f, panelY - panelH * 0.5f, 308.0f, panelH, 0x181430, 0.98f);
        g_gfx.strokeRect(ox + 26.0f, panelY - panelH * 0.5f, 308.0f, panelH, 2.0f, 0x5d4e9e);

        float titleY = panelY - panelH * 0.5f + 13.0f;
        g_gfx.drawText(ox + 180.0f, titleY, opts_.title, 8.0f, 0xf49ac1, 0.5f, 0.5f);

        float inputY = titleY + 18.0f;
        g_gfx.fillRect(ox + 44.0f, inputY - 10.0f, 272.0f, 20.0f, 0x100d24, 1.0f);
        g_gfx.strokeRect(ox + 44.0f, inputY - 10.0f, 272.0f, 20.0f, 1.0f, 0xffe066);

        std::string disp = value_ + (blinkOn_ ? "_" : " ");
        g_gfx.drawText(ox + 180.0f, inputY, disp, 8.0f, 0xffe066, 0.5f, 0.5f);

        const auto& rows = getRows();
        float keyStartY = keyStartY_();
        for (int r = 0; r < static_cast<int>(rows.size()); ++r) {
            const auto& rkeys = rows[r];
            int n = static_cast<int>(rkeys.size());
            bool isActionRow = (r == static_cast<int>(rows.size()) - 1);
            float keyW = isActionRow ? 46.0f : 22.0f;
            float gap = isActionRow ? 6.0f : 2.0f;
            float totalW = static_cast<float>(n) * keyW + static_cast<float>(n - 1) * gap;
            float startX = ox + 180.0f - totalW * 0.5f;
            float ky = keyStartY + static_cast<float>(r) * 20.0f;

            for (int c = 0; c < n; ++c) {
                float kx = startX + static_cast<float>(c) * (keyW + gap);
                bool focused = (r == row_ && c == col_);
                g_gfx.fillRect(kx, ky - 8.5f, keyW, 17.0f, focused ? 0x2e2459u : 0x100d24u, 1.0f);
                g_gfx.strokeRect(kx, ky - 8.5f, keyW, 17.0f, focused ? 2.0f : 1.0f, focused ? 0xffe066u : 0x4a3b7du);

                std::string lbl = rkeys[c];
                if (lbl.size() == 1 && std::isalpha(static_cast<unsigned char>(lbl[0])) && !shift_ && !opts_.uppercaseOnly) {
                    lbl[0] = static_cast<char>(std::tolower(static_cast<unsigned char>(lbl[0])));
                }
                uint32_t col = focused ? 0xffe066u : (lbl == "OK" ? 0x66ffd9u : (lbl == "CAN" ? 0xf49ac1u : 0xffffffu));
                g_gfx.drawText(kx + keyW * 0.5f, ky, lbl, 8.0f, col, 0.5f, 0.5f);
            }
        }
    }

private:
    inline static VirtualKeyboard* s_current_ = nullptr;

    // Key geometry on the GamePad's 427x240 screen
    void gpKeyRect(const std::vector<std::vector<std::string>>& rows, int r, int c, float& x, float& y, float& w, float& h) const {
        bool hasLog = !opts_.logLines.empty();
        const float rowY0 = hasLog ? 78.0f : 64.0f;
        const float rowStep = hasLog ? 29.0f : 32.0f;
        bool isAction = (r == static_cast<int>(rows.size()) - 1);
        int n = static_cast<int>(rows[r].size());
        w = isAction ? 58.0f : 36.0f;
        float gap = isAction ? 6.0f : 3.0f;
        h = 26.0f;
        float total = static_cast<float>(n) * w + static_cast<float>(n - 1) * gap;
        x = (static_cast<float>(Renderer::GAMEPAD_W) - total) * 0.5f + static_cast<float>(c) * (w + gap);
        y = rowY0 + static_cast<float>(r) * rowStep;
    }
    // Centre line of the first key row: panel top + title offset (13) + input box offset (18) + gap to the first row (24).
    float keyStartY_() const {
        bool hasLog = !opts_.logLines.empty();
        float panelY = hasLog ? 156.0f : 135.0f;
        float panelH = hasLog ? 174.0f : 158.0f;
        return panelY - panelH * 0.5f + 13.0f + 18.0f + 24.0f;
    }

    std::vector<std::vector<std::string>> getRows() const {
        std::vector<std::vector<std::string>> rows;
        rows.push_back({ "1","2","3","4","5","6","7","8","9","0" });
        rows.push_back({ "Q","W","E","R","T","Y","U","I","O","P" });
        rows.push_back({ "A","S","D","F","G","H","J","K","L" });
        rows.push_back({ "Z","X","C","V","B","N","M", "-", "_" });
        if (opts_.uppercaseOnly) {
            rows.push_back({ "DEL", "CLR", "OK", "CAN" });
        } else {
            rows.push_back({ "SHF", "SPC", "DEL", "OK", "CAN" });
        }
        return rows;
    }

    void pressKey(const std::string& k) {
        if (k == "SHF") {
            shift_ = !shift_;
            g_audio.playSfx(SfxId::Swing);
            return;
        }
        if (k == "DEL") {
            if (!value_.empty()) value_.pop_back();
            g_audio.playSfx(SfxId::Swing);
            if (opts_.onChange) opts_.onChange(value_);
            return;
        }
        if (k == "CLR") {
            value_.clear();
            g_audio.playSfx(SfxId::Swing);
            if (opts_.onChange) opts_.onChange(value_);
            return;
        }
        if (k == "CAN") {
            g_audio.playSfx(SfxId::Hit);
            visible_ = false;
            if (opts_.onCancel) opts_.onCancel();
            return;
        }
        if (k == "OK") {
            g_audio.playSfx(SfxId::Pickup);
            visible_ = false;
            if (opts_.onEnter) opts_.onEnter(value_);
            return;
        }
        if (static_cast<int>(value_.size()) >= opts_.maxLength) {
            g_audio.playSfx(SfxId::Hit);
            return;
        }
        char ch = (k == "SPC") ? ' ' : k[0];
        if (!opts_.allowSymbols && (ch == '-' || ch == '_' || ch == ' ')) {
            g_audio.playSfx(SfxId::Hit);
            return;
        }
        if (std::isalpha(static_cast<unsigned char>(ch)) && !shift_ && !opts_.uppercaseOnly) {
            ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
        }
        value_.push_back(ch);
        g_audio.playSfx(SfxId::Pickup);
        if (opts_.onChange) opts_.onChange(value_);
    }

    Options opts_;
    std::string value_;
    bool visible_ = false;
    bool shift_ = false;
    int row_ = 0;
    int col_ = 0;
    float blinkMs_ = 0.0f;
    bool blinkOn_ = true;
};
