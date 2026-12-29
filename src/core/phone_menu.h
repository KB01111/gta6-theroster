#pragma once

#include "core/company.h"

#include <functional>

namespace shellco {

class PhoneMenu {
public:
    enum class Button { up, down, left, right, select, back, erase, character };
    enum class View : unsigned { overview, crew, properties, settings };
    enum class Page { list, member, property, assign_property, staff, ledger, bases };
    struct Row {
        std::string label;
        std::string detail;
        std::function<void()> action;
        int loyalty{-1};
    };

    PhoneMenu() = default;
    PhoneMenu(const PhoneMenu&) = delete;
    PhoneMenu& operator=(const PhoneMenu&) = delete;
    void open(Company&);
    void sync(const Company&);
    bool input(Button button, char character = 0);
    View view() const { return view_; }
    const std::vector<Row>& rows() const { return rows_; }
    std::size_t selection() const { return selection_; }
    bool editing() const { return edit_.has_value(); }
    const std::string& prompt() const { return edit_prompt_; }
    const std::string& text() const { return edit_text_; }
    const std::string& status() const { return message_.empty() ? snapshot_->result : message_; }

private:
    void refresh();
    void overview(const Snapshot&);
    void crew(const Snapshot&);
    void properties(const Snapshot&);
    void settings(const Snapshot&);
    void show(Page, MemberId member = 0, std::string property = {});
    void start_edit(Command, std::string prompt, std::string initial = {});
    void send(Command);
    void add(std::string, std::string = {}, std::function<void()> = {}, int loyalty = -1);
    void command(std::string, Command, std::string detail = {});

    std::shared_ptr<const Snapshot> snapshot_;
    CommandQueue* queue_{};
    View view_{View::overview};
    Page page_{Page::list};
    MemberId member_{};
    std::string property_;
    Role pending_role_{Role::guard};
    std::vector<Row> rows_;
    std::size_t selection_{};
    std::optional<Command> edit_;
    std::string edit_prompt_;
    std::string edit_text_;
    std::string message_;
    bool owned_filter_{};
    bool pending_{};
};

}
