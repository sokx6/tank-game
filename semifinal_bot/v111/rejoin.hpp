// Candidate leg of a virtual vehicle's rejoin after leaving the opening path.
// Maintain the chosen corner briefly while it remains clear.
struct Rejoin {
    Vec corner;
    int until = -1;
    int next = 0;
};
