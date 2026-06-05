#include <iostream>
#include <vector>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <fstream>
#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <ctime>
#include <random>
#include "json.hpp"

using json = nlohmann::json;
using namespace std;

struct Match {
    string home_team;
    string away_team;
    string venue;
    bool is_alt_venue;
    
    // For outputting to json
    json toJson(int day) const {
        return json{{"day", day}, {"home_team", home_team}, {"away_team", away_team}, {"is_alt_venue", is_alt_venue}};
    }
};

struct Team {
    string code;
    string name;
    string home_venue;
    string alt_venue;
    bool has_alt;
    double alt_bonus_cr;
};

struct Parameters {
    double kappa;
    double p_exponent;
    double D0_limit_km;
    double eta;
    double q_exponent;
    double x0_limit_days;
    double delta_0_rust_cr;
    double delta_2_tired_cr;
    double delta_3_cooked_cr;
    double tau_star_days;
    double a_low_cr;
    double a_high_cr;
    double lambda_eq;
    double delta_0_disparity_km;
    vector<double> g_multiplier;
};

struct Bid {
    double alpha_cr;
    double beta_cr;
    double gamma_cr;
    unordered_set<int> preferred_days;
};

// Returns a normalized pair string for unordered matchups (e.g., CSK and MI -> "CSK_MI")
string getMatchupKey(const string& a, const string& b) {
    if (a < b) return a + "_" + b;
    return b + "_" + a;
}

class PowerPlaySolver {
public:
    vector<Team> teams;
    vector<Match> match_pool;
    unordered_set<string> blackouts;
    
    // State tracking
    unordered_map<string, int> team_last_played;
    unordered_map<string, int> matches_played;
    unordered_map<string, int> alt_venues_used;
    
    Parameters params;
    unordered_map<string, unordered_map<string, pair<double, double>>> travel_matrix; // venue -> venue -> {dist, cost}
    unordered_map<string, Bid> broadcaster_bids;

    PowerPlaySolver() {}

    void loadAll(const string& dir) {
        // Load Teams
        ifstream ft(dir + "/teams.json");
        json dt = json::parse(ft);
        for (const auto& item : dt) {
            Team t;
            t.code = item["code"];
            t.name = item["name"];
            t.home_venue = item["home_venue"];
            if (!item["alt_venue"].is_null()) {
                t.alt_venue = item["alt_venue"];
                t.has_alt = true;
            } else {
                t.alt_venue = "";
                t.has_alt = false;
            }
            t.alt_bonus_cr = item.value("alt_bonus_cr", 0.0);
            teams.push_back(t);
            team_last_played[t.code] = -10;
            matches_played[t.code] = 0;
            alt_venues_used[t.code] = 0;
        }

        // Load Blackouts
        ifstream fb(dir + "/blackouts.json");
        json db = json::parse(fb);
        for (const auto& item : db) {
            string venue = item["venue"];
            int day = item["day"];
            blackouts.insert(venue + "_" + to_string(day));
        }

        // Load Parameters
        ifstream fp(dir + "/parameters.json");
        json dp = json::parse(fp);
        params.kappa = dp["kappa"];
        params.p_exponent = dp["p_exponent"];
        params.D0_limit_km = dp["D0_limit_km"];
        params.eta = dp["eta"];
        params.q_exponent = dp["q_exponent"];
        params.x0_limit_days = dp["x0_limit_days"];
        params.delta_0_rust_cr = dp["delta_0_rust_cr"];
        params.delta_2_tired_cr = dp["delta_2_tired_cr"];
        params.delta_3_cooked_cr = dp["delta_3_cooked_cr"];
        params.tau_star_days = dp["tau_star_days"];
        params.a_low_cr = dp["a_low_cr"];
        params.a_high_cr = dp["a_high_cr"];
        params.lambda_eq = dp["lambda_eq"];
        params.delta_0_disparity_km = dp["delta_0_disparity_km"];
        params.g_multiplier = dp["g_multiplier"].get<vector<double>>();

        // Load Travel Matrix
        ifstream ftr(dir + "/travel_matrix.json");
        json dtr = json::parse(ftr);
        for (auto it = dtr.begin(); it != dtr.end(); ++it) {
            string from = it.key();
            for (auto it2 = it.value().begin(); it2 != it.value().end(); ++it2) {
                string to = it2.key();
                travel_matrix[from][to] = {it2.value()[0], it2.value()[1]};
            }
        }

        // Load Bids
        ifstream fbb(dir + "/broadcaster_bids.json");
        json dbb = json::parse(fbb);
        for (const auto& item : dbb) {
            Bid b;
            b.alpha_cr = item["alpha_cr"];
            b.beta_cr = item["beta_cr"];
            b.gamma_cr = item["gamma_cr"];
            for (int d : item["preferred_days"]) b.preferred_days.insert(d);
            broadcaster_bids[getMatchupKey(item["team_a"], item["team_b"])] = b;
        }

        generateMatchPool();
        cout << "Loaded all data successfully." << endl;
    }

    void generateMatchPool() {
        for (const auto& home : teams) {
            for (const auto& away : teams) {
                if (home.code != away.code) {
                    Match m;
                    m.home_team = home.code;
                    m.away_team = away.code;
                    m.venue = home.home_venue;
                    m.is_alt_venue = false;
                    match_pool.push_back(m);
                }
            }
        }
    }

    bool isValid(const Match& match, int day) {
        if (day - team_last_played[match.home_team] <= 1) return false;
        if (day - team_last_played[match.away_team] <= 1) return false;

        string blackout_key = match.venue + "_" + to_string(day);
        if (blackouts.find(blackout_key) != blackouts.end()) return false;

        if (match.is_alt_venue) {
            if (alt_venues_used[match.home_team] >= 2) return false;
        }

        int home_new_count = matches_played[match.home_team] + 1;
        int away_new_count = matches_played[match.away_team] + 1;
        
        int min_matches = 100, max_matches = 0;
        for (const auto& pair : matches_played) {
            int count = pair.second;
            if (pair.first == match.home_team) count = home_new_count;
            else if (pair.first == match.away_team) count = away_new_count;
            
            if (count < min_matches) min_matches = count;
            if (count > max_matches) max_matches = count;
        }
        
        if (max_matches - min_matches > 4) return false;
        return true;
    }

    void playMatch(const Match& match, int day) {
        team_last_played[match.home_team] = day;
        team_last_played[match.away_team] = day;
        matches_played[match.home_team]++;
        matches_played[match.away_team]++;
        if (match.is_alt_venue) alt_venues_used[match.home_team]++;
    }

    void undoMatch(const Match& match, int prev_home_last, int prev_away_last) {
        team_last_played[match.home_team] = prev_home_last;
        team_last_played[match.away_team] = prev_away_last;
        matches_played[match.home_team]--;
        matches_played[match.away_team]--;
        if (match.is_alt_venue) alt_venues_used[match.home_team]--;
    }

    bool solve(int day, vector<Match>& remaining, vector<Match>& schedule) {
        if (day > 56) return true;

        static std::mt19937 g(12345);
        std::shuffle(remaining.begin(), remaining.end(), g);

        for (size_t i = 0; i < remaining.size(); ++i) {
            Match current_match = remaining[i];

            if (isValid(current_match, day)) {
                int prev_home = team_last_played[current_match.home_team];
                int prev_away = team_last_played[current_match.away_team];
                
                playMatch(current_match, day);
                schedule[day] = current_match;

                vector<Match> next_remaining = remaining;
                next_remaining.erase(next_remaining.begin() + i);

                if (solve(day + 1, next_remaining, schedule)) {
                    return true;
                }

                undoMatch(current_match, prev_home, prev_away);
            }
        }
        return false; 
    }
};

class PowerPlayOptimizer {
public:
    PowerPlaySolver checker;
    
    double calculateScore(const vector<Match>& schedule, bool verbose = false) {
        double R1 = 0.0, R2 = 0.0;
        double C1 = 0.0, C2 = 0.0, C3 = 0.0, C4 = 0.0, C5 = 0.0, C6 = 0.0;
        
        // Helper structures
        unordered_map<string, vector<pair<int, string>>> team_sequence; // code -> {day, venue}
        
        // Preprocess sequence & Calculate R1, R2, C4
        for (int day = 1; day <= 56; ++day) {
            const Match& m = schedule[day];
            team_sequence[m.home_team].push_back({day, m.venue});
            team_sequence[m.away_team].push_back({day, m.venue});
            
            // R1: Broadcaster
            string matchKey = getMatchupKey(m.home_team, m.away_team);
            const Bid& bid = checker.broadcaster_bids[matchKey];
            if (bid.preferred_days.find(day) != bid.preferred_days.end()) {
                R1 += bid.alpha_cr;
            } else if (day % 7 == 1 || day % 7 == 0) { // Weekend
                R1 += bid.beta_cr;
            } else {
                R1 += bid.gamma_cr;
            }

            // R2: Alt venue
            if (m.is_alt_venue) {
                // Find team object
                for(const auto& t : checker.teams) {
                    if (t.code == m.home_team) {
                        R2 += t.alt_bonus_cr;
                        break;
                    }
                }
            }
            
            // C4: Density
            auto calc_density = [&](const string& tcode) {
                int count = 0;
                for (int p_day = day - 7; p_day < day; ++p_day) {
                    if (p_day < 1) continue;
                    if (schedule[p_day].home_team == tcode || schedule[p_day].away_team == tcode) count++;
                }
                if (count == 0) C4 += checker.params.delta_0_rust_cr;
                else if (count == 2) C4 += checker.params.delta_2_tired_cr;
                else if (count >= 3) C4 += checker.params.delta_3_cooked_cr;
            };
            calc_density(m.home_team);
            calc_density(m.away_team);
        }
        
        double max_D = 0.0, min_D = 1e9;
        
        // C1, C2, C3, C5 per team
        for (const auto& t : checker.teams) {
            const auto& seq = team_sequence[t.code];
            double D_T = 0.0;
            
            for (size_t k = 0; k < seq.size() - 1; ++k) {
                int day_k = seq[k].first;
                string v_k = seq[k].second;
                int day_k_next = seq[k+1].first;
                string v_k_next = seq[k+1].second;
                
                // Travel
                if (v_k != v_k_next) {
                    double dist = checker.travel_matrix[v_k][v_k_next].first;
                    double cost = checker.travel_matrix[v_k][v_k_next].second;
                    D_T += dist;
                    int week_next = ceil((double)day_k_next / 7.0);
                    double gw = checker.params.g_multiplier[min(max(week_next - 1, 0), 7)];
                    C1 += cost * gw;
                }
                
                // C3: Stay
                int stay_days = day_k_next - day_k;
                if (v_k_next != t.home_venue) {
                    if (stay_days > checker.params.x0_limit_days) {
                        C3 += checker.params.eta * pow(stay_days - checker.params.x0_limit_days, checker.params.q_exponent);
                    }
                }
                
                // C5: Gap
                double gap = stay_days;
                double tau_s = checker.params.tau_star_days;
                if (gap <= tau_s) {
                    C5 += checker.params.a_low_cr * pow(tau_s - gap, 2);
                } else {
                    C5 += checker.params.a_high_cr * pow(gap - tau_s, 2);
                }
            }
            
            // C2: Distance Fatigue
            if (D_T > checker.params.D0_limit_km) {
                C2 += checker.params.kappa * pow(D_T - checker.params.D0_limit_km, checker.params.p_exponent);
            }
            
            if (D_T > max_D) max_D = D_T;
            if (D_T < min_D) min_D = D_T;
        }
        
        // C6: Equity
        double equity = max_D - min_D - checker.params.delta_0_disparity_km;
        if (equity > 0) {
            C6 += checker.params.lambda_eq * equity;
        }
        
        double total_rev = R1 + R2;
        double total_pen = C1 + C2 + C3 + C4 + C5 + C6;
        
        if (verbose) {
            cout << "\n=== FINAL SCHEDULE SCORE BREAKDOWN ===" << endl;
            cout << "REVENUE STREAMS:" << endl;
            cout << "  [+] R1 (Broadcaster Bids) : " << R1 << " Cr" << endl;
            cout << "  [+] R2 (Alt Venue Bonus)  : " << R2 << " Cr" << endl;
            cout << "  --------------------------------" << endl;
            cout << "  TOTAL REVENUE             : " << total_rev << " Cr\n" << endl;

            cout << "PENALTY COSTS:" << endl;
            cout << "  [-] C1 (Travel Cost)      : " << C1 << " Cr" << endl;
            cout << "  [-] C2 (Distance Fatigue) : " << C2 << " Cr" << endl;
            cout << "  [-] C3 (Away Stay Penalty): " << C3 << " Cr" << endl;
            cout << "  [-] C4 (Density Penalty)  : " << C4 << " Cr" << endl;
            cout << "  [-] C5 (Rest Gap Penalty) : " << C5 << " Cr" << endl;
            cout << "  [-] C6 (Travel Equity)    : " << C6 << " Cr" << endl;
            cout << "  --------------------------------" << endl;
            cout << "  TOTAL PENALTIES           : " << total_pen << " Cr\n" << endl;
            
            cout << "==================================" << endl;
            cout << "FINAL OBJECTIVE SCORE (J)   : " << total_rev - total_pen << " Cr" << endl;
            cout << "==================================\n" << endl;
        }
        
        return total_rev - total_pen;
    }

    bool isEntireScheduleValid(const vector<Match>& sched) {
        for (const auto& t : checker.teams) {
            checker.team_last_played[t.code] = -10;
            checker.matches_played[t.code] = 0;
            checker.alt_venues_used[t.code] = 0;
        }

        for (int day = 1; day <= 56; ++day) {
            if (!checker.isValid(sched[day], day)) return false;
            checker.playMatch(sched[day], day);
        }
        return true;
    }

    pair<double, vector<Match>> optimize(vector<Match>& current_schedule) {
        double current_score = calculateScore(current_schedule);
        vector<Match> best_schedule = current_schedule;
        double best_score = current_score;

        cout << "Initial Base Score: " << current_score << " Cr" << endl;

        double temperature = 1000.0; // Lowered temp a bit for faster stabilization
        double cooling_rate = 0.99999;
        int iterations = 1000000;

        for (int i = 0; i < iterations; ++i) {
            int dayA = 1 + rand() % 56;
            int dayB = 1 + rand() % 56;
            
            vector<Match> neighbor = current_schedule;
            swap(neighbor[dayA], neighbor[dayB]);

            // Optional Mutator: Randomly toggle Alt Venues
            if (rand() % 10 == 0) {
                int dayC = 1 + rand() % 56;
                // Only toggle if home team has alt venue
                string home = neighbor[dayC].home_team;
                Team tObj;
                bool found = false;
                for(const auto& t : checker.teams) {
                    if (t.code == home) { tObj = t; found = true; break; }
                }
                
                if (found && tObj.has_alt) {
                    neighbor[dayC].is_alt_venue = !neighbor[dayC].is_alt_venue;
                    neighbor[dayC].venue = neighbor[dayC].is_alt_venue ? tObj.alt_venue : tObj.home_venue;
                }
            }

            if (isEntireScheduleValid(neighbor)) {
                double neighbor_score = calculateScore(neighbor);
                double delta = neighbor_score - current_score;

                if (delta > 0) {
                    current_schedule = neighbor;
                    current_score = neighbor_score;
                    if (current_score > best_score) {
                        best_score = current_score;
                        best_schedule = current_schedule;
                        if (i % 100000 == 0) cout << "[Iter " << i << "] New Best Score: " << best_score << " Cr" << endl;
                    }
                } else {
                    double acceptance_prob = exp(delta / temperature);
                    double random_val = (double)rand() / RAND_MAX;
                    if (random_val < acceptance_prob) {
                        current_schedule = neighbor;
                        current_score = neighbor_score;
                    }
                }
            }
            
            temperature *= cooling_rate;
        }
        
        return {best_score, best_schedule};
    }
};

int main(int argc, char* argv[]) {
    if (argc < 2) {
        cerr << "Usage: ./solver <instance_directory>" << endl;
        return 1;
    }
    string instance_dir = argv[1];
    
    srand(time(NULL));
    PowerPlayOptimizer optimizer;
    optimizer.checker.loadAll(instance_dir);

    double global_best_score = -1e9;
    vector<Match> global_best_schedule;

    for (int run = 1; run <= 10; ++run) {
        vector<Match> final_schedule(57);
        cout << "\n--- RUN " << run << " ---" << endl;
        cout << "Phase 1: Finding valid baseline via backtracking..." << flush;
        
        // Ensure state is clean before starting
        for (const auto& t : optimizer.checker.teams) {
            optimizer.checker.team_last_played[t.code] = -10;
            optimizer.checker.matches_played[t.code] = 0;
            optimizer.checker.alt_venues_used[t.code] = 0;
        }

        if (optimizer.checker.solve(1, optimizer.checker.match_pool, final_schedule)) {
            cout << " SUCCESS!" << endl;
            cout << "Phase 2: Running Simulated Annealing Optimization (1M Iterations)..." << endl;
            pair<double, vector<Match>> result = optimizer.optimize(final_schedule);
            double run_score = result.first;
            vector<Match> run_schedule = result.second;
            
            cout << "Sweep #" << run << " | Local Best Score: " << run_score << " Cr" << endl;
            
            if (run_score > global_best_score) {
                global_best_score = run_score;
                global_best_schedule = run_schedule;
                cout << "  -> NEW GLOBAL BEST! (" << global_best_score << " Cr)" << endl;
            }
        } else {
            cout << "\nFAILED to find a valid baseline schedule." << endl;
        }
    }

    cout << "\n==================================" << endl;
    cout << "GLOBAL BEST MULTI-START SCORE: " << global_best_score << " Cr" << endl;
    cout << "==================================" << endl;

    if (!global_best_schedule.empty()) {
        optimizer.calculateScore(global_best_schedule, true);
        
        json j_out = json::object();
        json j_matches = json::array();
        for(int day = 1; day <= 56; ++day) {
            j_matches.push_back(global_best_schedule[day].toJson(day));
        }
        j_out["matches"] = j_matches;
        string out_path = instance_dir + "/schedule.json";
        ofstream out(out_path);
        out << j_out.dump(4);
        cout << "Wrote global best optimized schedule to " << out_path << endl;
    }

    return 0;
}
