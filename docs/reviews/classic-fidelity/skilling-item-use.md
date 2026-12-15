# Networking replay for Classic item use

The prompt is part of the private skilling draft profile `0x534b4c01`. Start the same reviewed build on the private display and use `elserver --skilling-draft --port PORT` and `elclient --skilling-draft --port PORT` for each client. Use the pinned preview cache. Capture the actor and observer at native 765×503 and letterboxed 1670×1077. Restart the fixture as needed to replenish Logs and reset fire sites.

1. With Inventory active, choose **Use** on the Tinderbox. The selected slot remains underlined and the composer shows **Click the other item to use the tinderbox with the logs.** Click Logs. Repeat with Logs selected first. Each order emits one Light Log request with the same slot roles and the inventory revision current for that selection.
2. Choose **Use**, then press Escape. The prompt and underline clear. Clicking the other item sends no Light Log request. Repeat by leaving Inventory for Skills. Returning to Inventory does not restore the selection.
3. Start an ignition, then choose **Use** again before the first ignition commits. Wait for the complete owner tick that consumes a Log and changes the bag revision. The prompt and underline clear. Selecting the other item shows the inventory-changed message and emits no second Light Log request. Select Use again with the new revision and retry on clear ground near the pit.
4. Try ignition outside the legal area. Verify the authoritative clear-ground rejection, unchanged items and XP, and a fresh successful request after walking to legal ground. On success only the actor receives the consumed Log and 40 Firemaking XP in a complete tick. The observer receives neither owner inventory nor owner XP feedback.
5. Check that the legacy profile shows no item-use prompt. Run the ordinary Copper hover and click as a separate preview control.

The focused fixture exercises native and letterboxed menu rows, dismissal, stale selection, and a fresh retry through the existing selection and revision helpers. Confirm the visible prompt and Escape behavior in the private replay.
