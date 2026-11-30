using UnityEngine;
using System.Collections;
using System.Collections.Generic;

// Pulser: IEnumerator Start() is a coroutine. Every second it changes the cube's size and says so in the Console.
public class Pulser : MonoBehaviour
{
    [Tooltip("Seconds between steps")]
    public float interval = 1f;

    private List<float> sizes = new List<float> { 1f, 1.5f, 2f, 1.5f };
    private Dictionary<string, int> counts = new Dictionary<string, int>();
    private int step;

    IEnumerator Start()
    {
        while (true)
        {
            float size = sizes[step % sizes.Count];
            transform.localScale = Vector3.one * size;
            string word;
            switch (step % 4)
            {
                case 0: word = "small"; break;
                case 2: word = "big"; break;
                default: word = "middle"; break;
            }
            if (!counts.ContainsKey(word)) counts[word] = 0;
            counts[word] += 1;
            Debug.Log($"Pulser step {step}: {word} ({size:F1}), {counts[word]} times so far");
            step++;
            yield return new WaitForSeconds(interval);
        }
    }
}
